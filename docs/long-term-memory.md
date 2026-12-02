# Long-term memory design

[Documentation](README.md) | [简体中文](zh-CN/long-term-memory.md)

This specification is based on HaloOS 1.8.0 and defines proposed behavior and acceptance criteria. Long-term memory consists of short, user-approved records that remain available across conversations and reboots. Requests include only records relevant to the current question. Recent turns, `/remember` notes, and the `/compact` summary continue to provide conversation context. `/new` clears the current conversation. Memory commands manage durable records. [Current context implementation](../kernel/context.c)

## User interaction

The GUI and CLI share the `/memory` commands. The GUI displays a scrollable panel for records and candidates. The CLI supports the same actions through record IDs. `TEXT` accepts the rest of the input as UTF-8 text, including Pinyin input and Chinese punctuation.

| Action | Command | Behavior |
| --- | --- | --- |
| View and find | `/memory`, `/memory search TEXT`, `/memory show ID` | Show the scope, enablement and save status, record metadata, and text. Search runs locally. |
| Add and correct | `/memory add TYPE TEXT`, `/memory edit ID TEXT` | Add or edit text manually. Edits retain the ID and advance the revision. |
| Edit retrieval settings | `/memory meta ID` | Open an editor for tags and expiration. Global preferences can be marked as always applicable. |
| Delete and clear | `/memory delete ID`, `/memory clear` | Preview the target or all records in the current scope and request confirmation. |
| Select scope | `/memory scope global`, `/memory scope project NAME` | Project scope can read the active project and global memory. Global scope reads global memory only. Writes target the active scope. |
| Control model use | `/memory on`, `/memory off`, `/memory used` | Grant or revoke recall for the current model profile, or inspect records included in the latest request. Local inspection and editing are available with recall disabled. |
| Private conversation | `/memory private`, `/memory normal` | Switching ends the current conversation and clears its temporary context. Private mode skips recall, proposals, and durable memory writes. Messages still go to the configured model endpoint. |

For example, select `project HaloOS` and enter `/memory add fact The VMware test guest uses an e1000 NIC`. Once the data disk save is confirmed, the record will be available after reboot when the same project is selected. With recall enabled for the endpoint, asking which NIC the VMware test guest should use can retrieve the record. `/memory used` shows what the request included.

The confirmation panel shows the action and a short-lived token. In the CLI, use `/memory confirm TOKEN` or `/memory cancel`. Boot starts in global scope. Starting a new conversation carries the active scope and privacy mode forward.

### Model suggestions

Add an opt-in built-in tool named `memory_propose`. Its single string argument, `input`, must match a contiguous excerpt of the current interactive user message verbatim and is limited to 768 bytes. After verifying the source, HaloOS holds the proposal in RAM for review. The user can edit the text, select the type and scope, and decide whether to save. Ordinary replies, summaries, skills, files, and other tool output cannot create records directly. Confirmation is tied to the proposal ID, source turn, and scope. Dismissing a proposal, starting a new conversation, switching environments, or cancelling an incomplete reply discards it.

The tool result tells the model that a proposal awaits review. The interface reports a save after local confirmation and durable commit. A replay uses the existing result, and a given turn and call ID create at most one proposal. `memory_propose` uses the existing single active tool slot and one local invocation per turn, so users switch to it from a tool such as `halo_command`. Automatic recall is built into request preparation and consumes no tool calls. [Extension system](extensions.md)

## Record model and conflicts

| Field | Rule |
| --- | --- |
| ID and revision | IDs increase within a store and are never reused. Revision checks prevent a stale panel from overwriting a newer edit. |
| Scope and type | Scope is `global` or a named project. Type is `preference`, `fact`, or `decision`. |
| Text and tags | Up to 768 UTF-8 bytes of text and four optional tags of up to 24 bytes each for aliases and search. |
| Provenance | Record whether the user added the text directly or approved a model proposal. Identify the source by conversation and turn IDs without saving the full transcript. |
| Dates and retention | Record trusted creation, edit, and optional expiration times when available. Keep records until user removal by default. If time is unavailable, sort by ID and revision and withhold expiring records from automatic recall. They remain visible locally. |

In the same scope and type, an exact normalized duplicate returns the existing ID. For a similar proposal, the review panel shows relevant records and lets the user add a separate entry or replace one. A correction to a known fact edits the original ID. Keep the provenance of potentially conflicting records and ask the user to verify them. A current explicit instruction governs the current answer. Persistent corrections still go through editing or confirmation. Expired records remain available for local inspection and deletion. When capacity is exhausted, ask the user to free room and preserve existing records.

## Recall for each request

1. **Filter.** Require permission for the active endpoint, interactive user input, normal mode, and an available store. Consider only unexpired records in the active project and global scope. Private mode, a provider change, or a store read failure yields an empty selection.
2. **Match locally.** Search using the original question, with the active project name available as a scope filter. Fold ASCII case and fullwidth ASCII for matching. Match English, numbers, and identifiers by token and Chinese primarily by adjacent character bigrams. Search text and tags and ignore common stop words. Require at least two distinct Chinese bigram matches or one complete eligible English token, identifier, or tag. Rank complete token and tag matches before query coverage. Project scope and recency break ties. Up to two slots may be used for global response preferences the user has marked always applicable. A current explicit request takes priority.
3. **Budget.** Include up to four records and 2 KiB of UTF-8, counting identifiers and delimiters. Fit the block within the remaining 32 KiB context budget after the question, conversation context, and skill. If needed, drop whole records from the end. The 2 KiB quota is a design ceiling. The endpoint sets its own token limit.
4. **Freeze the turn.** Capture selected IDs and revisions. Serialize text in a distinct, properly escaped JSON quotation block in ordinary requests. Use the same selection for Responses and Chat Completions. System guidance identifies it as historical data that may inform answers. Record text cannot grant tool permissions. Omit the block from compression requests so it does not enter the summary through that path. Automatic reconnects and tool-result submissions reuse the frozen selection. A manual `/retry` selects again using current permissions and records. [Request construction](../kernel/context.c), [Treat quoted content as data](https://model-spec.openai.com/2025-09-12.html#ignore-untrusted-data-by-default)

Retrieval uses a bounded in-memory scan and query term set inside the guest. Cap the store at 512 records with an independent serialized-size limit. Acceptance targets are below 2 MiB of peak memory overhead and under 20 ms at P95 for recall against a full store on a 1 vCPU, 256 MiB guest. Adding vector models or external search is a separate design decision because it affects image size, latency, and data routing.

## Persistence and recovery

Use `/data/HaloOS/memory/` on the primary FAT32 data disk. Represent snapshots in a versioned, little-endian binary format to bound parsing and support fault injection. Records have length prefixes, fixed fields, and UTF-8 text. The search structure can be rebuilt from records. Initialize two fixed-size 512 KiB files, `store.a` and `store.b`, for 1 MiB total. The header contains the format version, generation, record count, next ID, and payload length. A separate sector contains a commit marker, generation, and snapshot checksum. The CRC detects corruption.

- **Commit.** Serialize changes through the storage worker and hold edits in a draft. Durably invalidate the inactive slot's old marker, write the header and payload, flush, then write the commit trailer and flush again. Mirror the same generation into the older slot. Report a save and publish the new generation for recall only after both slots are committed and flushed. Use the existing `CTRL_SYNC` path to the virtual disk.
- **Boot.** Validate both slots and select the highest valid generation. Reject invalid lengths, trailers, CRCs, duplicate IDs, and invalid UTF-8. When generations differ or only one slot is usable, rebuild the mirror from the highest valid generation. Allow local read-only inspection until repair completes. Preserve the original files and pause long-term memory if equally ranked valid slots differ, existing files have no valid slot, or a committed snapshot uses an unknown format. Without a data disk, chat stays available and writes report that no disk is available.
- **Delete and correct.** Use the same two-slot commit as for additions. Clearing writes an empty snapshot and retains the next ID. After confirmation, recovery from either surviving slot excludes obsolete text and preserves the latest ID counter.
- **Failure and shutdown.** Distinguish pending, saved, and failed operations in the interface. After a flush failure, retain the last valid snapshot for recovery and identify the incomplete step. On shutdown, stop taking new changes and finish or report queued writes through the storage shutdown path. Inject failures during header, payload, trailer, flush, and mirror operations. FAT metadata or whole-disk damage can still affect both slots. [HaloOS disk flush](../kernel/volume.c), [FatFs file synchronization](https://elm-chan.org/fsw/ff/doc/sync.html), [FatFs device synchronization](https://elm-chan.org/fsw/ff/doc/dioctl.html)

## Permissions and data boundaries

- **Endpoint permission.** Automatic recall is off by default. Enabling it displays the destination and whether HTTP sends plaintext. Persist the permission with the endpoint and credentials in the same versioned model profile. Older profiles default to off. Changing the endpoint or authentication identity disables recall immediately and requires renewed authorization. Revoking permission or entering private mode cancels in-flight requests and retry attempts that contain the previous snapshot.
- **Direct user actions.** Accept memory management actions from GUI keys and the trusted shell input queue. Ordinary HPXs can call `SESSION_SLASH` and `SESSION_CHAT`, so those calls cannot prove interactive origin. Handle `/memory` at the trusted CLI boundary and mark a manually submitted `chat` turn there. Program-initiated chat uses a separate temporary context and skips recall and proposals, so it cannot obtain memory through interactive history. Bind confirmation to the exact action, record, and revision. Expired or consumed confirmations are invalid.
- **System file permissions.** Protect `/data/HaloOS/memory/` at the common filesystem service boundary using canonical paths. Cover FAT aliases, case differences, and attempts to rename, delete, or copy a parent. Exclude listing contents, record text, and raw proposals from serial output, diagnostic logs, and ordinary command echo. Credential setup is outside the proposal source. Reject known credential fields and common key formats. Arbitrary text cannot be reliably classified as secret.
- **Deletion scope.** Deletion applies to the live guest store, its recovery slots, and future recall. A conversation may still include previously mentioned text. Start a new conversation to avoid resending it as history. VMDKs, host backups, and provider copies follow their own retention policies. Checksums detect corruption, and readers with virtual disk access can see the plaintext.

## Acceptance criteria

| Area | Cases |
| --- | --- |
| Lifecycle | Reboot after manual and approved writes. Recall within the same project and isolate another project. Preserve IDs on edits. After confirmed deletion, corrupt either slot and verify that the old record stays absent. |
| Resilience | Simulate full and read-only disks, invalid headers and CRCs, interruptions, and failed shutdown flushes. Migrate older profiles and preserve unknown formats. Keep ordinary chat available during disk faults. |
| Protocols | Check request bodies, escaping, byte ceilings, and compression for both Responses and Chat Completions. Verify consistent automatic reconnects and tool results, and manual retries with current permissions. |
| Permissions | Attempt reads and writes with unauthorized HPXs, tool output, and forged confirmations. Test path aliases, endpoint and authentication changes, private mode, and retries after deletion. |
| Retrieval | Use bilingual cases for exact identifiers, paraphrases, updated facts, temporal constraints, unanswerable questions, and cross-project interference. Report hit rate, false injection, and correct abstention separately. Use at least 100 fixed evaluation queries. Target 90% Top-4 hits for answerable cases and at most 5% false injection for unanswerable cases. [LongMemEval evaluation dimensions](https://arxiv.org/abs/2410.10813) |

Use the existing local protocol, storage, and fault-injection harnesses for component tests. Confirm the complete image remains within 32 MiB after implementation. VMware acceptance covers the user enabling recall, saving a record, powering down, restarting, and recalling it.
