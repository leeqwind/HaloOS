// Included by the pinned lwIP resolver after its DNS response checks.
static struct dns_table_entry *
dns_answer_entry(const char *host, const ip_addr_t *primary)
{
  unsigned i;
  for (i = 0; i < DNS_TABLE_SIZE; ++i) {
    struct dns_table_entry *entry = &dns_table[i];
    if (entry->state == DNS_STATE_DONE && ip_addr_eq(&entry->ipaddr, primary) &&
        lwip_stricmp(entry->name, host) == 0) {
      return entry;
    }
  }
  return NULL;
}

unsigned
dns_cached_answers(const char *host, const ip_addr_t *primary, ip_addr_t answers[DNS_ANSWER_LIMIT])
{
  const struct dns_table_entry *entry = dns_answer_entry(host, primary);
  unsigned count = entry ? entry->alternate_count : 0;
  if (count) {
    MEMCPY(answers + 1, entry->alternates, count * sizeof(*answers));
  }
  answers[0] = *primary;
  return count + 1;
}

void
dns_forget_answer(const char *host, const ip_addr_t *primary)
{
  struct dns_table_entry *entry = dns_answer_entry(host, primary);
  if (entry) {
    entry->state = DNS_STATE_UNUSED;
  }
}

/* Expand labels so an owner encoded with a compression pointer can be compared
 * with the same owner encoded literally. DNS pointers refer to prior data. */
static int
dns_answer_owner(const struct pbuf *p, u16_t offset, u8_t name[255])
{
  unsigned size = 0;
  while (offset < p->tot_len && size < 255) {
    int label = pbuf_try_get_at(p, offset);
    if (label >= 0xc0) {
      int low = pbuf_try_get_at(p, offset + 1);
      unsigned pointer = ((label & 0x3f) << 8) | (unsigned)low;
      if (low < 0 || pointer >= offset) {
        return 0;
      }
      offset = (u16_t)pointer;
      continue;
    }
    if (label < 0 || label > 63 || size + 1 + label > 255 ||
        offset + 1 + label > p->tot_len) {
      return 0;
    }
    name[size++] = (u8_t)label;
    ++offset;
    if (!label) {
      return (int)size;
    }
    while (label--) {
      int ch = pbuf_try_get_at(p, offset++);
      name[size++] = (u8_t)lwip_tolower(ch);
    }
  }
  return 0;
}

static u32_t
dns_collect_answers(struct dns_table_entry *entry, struct pbuf *p,
                    const struct dns_answer *primary, u16_t owner, u16_t offset, u16_t remaining)
{
  struct dns_answer answer;
  u8_t first_name[255], name[255];
  unsigned next = offset + lwip_ntohs(primary->len);
  u32_t ttl = lwip_ntohl(primary->ttl);
  int first_size = dns_answer_owner(p, owner, first_name);
  entry->alternate_count = 0;
  while (first_size && remaining-- && next < p->tot_len &&
         entry->alternate_count < DNS_ANSWER_LIMIT - 1) {
    u16_t name_offset = (u16_t)next;
    u16_t header = dns_skip_name(p, name_offset);
    if (header == 0xffff || (unsigned)header + SIZEOF_DNS_ANSWER > p->tot_len ||
        pbuf_copy_partial(p, &answer, SIZEOF_DNS_ANSWER, header) != SIZEOF_DNS_ANSWER) {
      break;
    }
    offset = (u16_t)(header + SIZEOF_DNS_ANSWER);
    next = offset + lwip_ntohs(answer.len);
    if (next > p->tot_len || answer.type != primary->type || answer.cls != primary->cls ||
        answer.len != primary->len || dns_answer_owner(p, name_offset, name) != first_size ||
        memcmp(first_name, name, (size_t)first_size) != 0) {
      continue;
    }
    ip_addr_t address;
    if (IP_IS_V6_VAL(entry->ipaddr)) {
      ip6_addr_p_t packed;
      pbuf_copy_partial(p, &packed, sizeof(packed), offset);
      ip_addr_copy_from_ip6_packed(address, packed);
    } else {
      ip4_addr_t packed;
      pbuf_copy_partial(p, &packed, sizeof(packed), offset);
      ip_addr_copy_from_ip4(address, packed);
    }
    if (ip_addr_eq(&entry->ipaddr, &address)) {
      continue;
    }
    unsigned i;
    for (i = 0; i < entry->alternate_count; ++i) {
      if (ip_addr_eq(&entry->alternates[i], &address)) {
        break;
      }
    }
    if (i == entry->alternate_count) {
      entry->alternates[entry->alternate_count++] = address;
      u32_t lifetime = lwip_ntohl(answer.ttl);
      if (lifetime < ttl) {
        ttl = lifetime;
      }
    }
  }
  return ttl;
}
