"""Exercise the chat controls through the real keyboard, HTTP serializer and streaming parser."""

import json


def test_context(h, send, take):
    h.host_command(b"config endpoint http://fixture.local/v1")
    h.host_command(b"chat")  # Return to the chat GUI.
    pin = '项目 "Halo" 使用 SATA\\0'
    summary = '已确认：数据目录是 "/data/资料"。'
    h.host_command(b"/new")
    h.host_key(129)  # Completes command names even in pinyin mode.
    for c in "/he":
        h.host_key(ord(c))
    h.host_key(9)
    assert h.host_draft() == b"/help"
    h.host_key(13)
    assert "/compact" in h.host_panel().decode()
    h.host_frame()
    h.host_key(27)
    h.host_key(129)
    send(h, "/help /retry")
    assert "不新增一轮" in h.host_panel().decode()
    h.host_key(27)
    send(h, "/nonsense")
    assert h.host_draft() == b"/nonsense" and not h.host_busy() and not take(h)
    h.host_key(27)
    assert h.host_draft() == b""

    def request():
        raw = b""
        for _ in range(64):
            h.host_poll()
            raw += take(h)
            if b"\r\n\r\n" in raw:
                headers, body = raw.split(b"\r\n\r\n", 1)
                length = int(
                    next(
                        x.split(b":")[1]
                        for x in headers.splitlines()
                        if x.startswith(b"Content-Length:")
                    )
                )
                if len(body) == length:
                    return json.loads(body)
        raise AssertionError("incomplete HTTP request")

    def answer(mode, text, complete=True):
        records = (
            [{"type": "response.output_text.delta", "delta": text}]
            if mode == "responses"
            else [{"choices": [{"delta": {"content": text}}]}]
        )
        if complete:
            records.append(
                {"type": "response.completed"} if mode == "responses" else "[DONE]"
            )
        data = b"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n\r\n"
        for e in records:
            data += (
                b"data: "
                + (
                    e if isinstance(e, str) else json.dumps(e, ensure_ascii=False)
                ).encode()
                + b"\n\n"
            )
        h.host_input(data, len(data))
        h.host_poll()

    def conversation(body, field):
        messages = body[field]
        if field == "messages":
            assert messages[0]["role"] == "system"
            assert "call halo_command with ls" in messages[0]["content"]
            return messages[1:]
        assert "call halo_command with ls" in body["instructions"]
        return messages

    for mode, field in (("responses", "input"), ("chat", "messages")):
        h.host_command(("config protocol " + mode).encode())
        send(h, "/new")
        h.host_command(("/remember " + pin).encode())
        send(h, "/context")
        assert pin in h.host_panel().decode() and not take(h)
        h.host_frame()
        h.host_key(27)
        for i in range(6):
            send(h, f"question-{i}")
            messages = conversation(request(), field)
            assert messages[0]["role"] == "user" and pin in messages[0]["content"]
            assert messages[-1] == {"role": "user", "content": f"question-{i}"}
            answer(mode, f"answer-{i}")
        count = h.host_count()
        for result in ("cancelled", "", "界" * 1025, summary):
            send(h, "/compact" if result == "cancelled" else "/retry")
            body = request()
            assert "tools" not in body
            messages = body[field]
            if mode == "responses":
                assert body["instructions"] and not body["store"]
            else:
                assert messages[0]["role"] == "system"
                messages = messages[1:]
            assert [m["content"] for m in messages[:-1]] == [
                s for i in range(3) for s in (f"question-{i}", f"answer-{i}")
            ]
            if result == "cancelled":
                answer(mode, "do not commit", False)
                h.host_key(128)  # Cancel from the other interface.
                send(h, "/stop")
                h.host_key(128)
            else:
                if result == summary:
                    answer(mode, "discard partial summary", False)
                    h.host_input(None, 0)
                    h.host_poll()
                    h.host_advance(100)
                    assert request() == body
                answer(mode, result)
            assert not h.host_busy() and h.host_count() == count
            send(h, "/context")
            panel = h.host_panel().decode()
            assert (summary in panel) == (
                result == summary
            ) and "do not commit" not in panel and "discard partial summary" not in panel
            h.host_key(27)
        send(h, "//literal")
        messages = conversation(request(), field)
        assert messages[0]["role"] == "user"
        assert pin in messages[0]["content"] and summary in messages[0]["content"]
        assert [m["content"] for m in messages[1:]] == [
            s for i in range(3, 6) for s in (f"question-{i}", f"answer-{i}")
        ] + ["/literal"]
        answer(mode, "ok")
        send(h, "/compact")
        messages = request()[field]
        assert any(summary in m["content"] for m in messages)
        assert all(pin not in m["content"] for m in messages)
        answer(mode, "滚动摘要")
        send(h, "/forget")
        send(h, "/context")
        assert (
            pin not in h.host_panel().decode() and "滚动摘要" in h.host_panel().decode()
        )
        h.host_key(27)
        send(h, "/new")
        send(h, "clean")
        assert conversation(request(), field) == [{"role": "user", "content": "clean"}]
        answer(mode, "ok")

    # A full display window and a full model history have distinct eviction rules.
    send(h, "/new")
    for i in range(24):
        send(h, f"q{i}")
        assert len(conversation(request(), "messages")) == 2 * i + 1
        if i == 7:
            send(h, "/stop")
            send(h, "/retry")
            assert len(conversation(request(), "messages")) == 2 * i + 1
        answer("chat", f"a{i}")
    send(h, "q24")
    messages = request()["messages"]
    assert messages[0]["role"] == "system" and messages[1]["content"] == "q0"
    assert messages[-2]["content"] == "a19" and all(
        m["content"] != "q24" for m in messages
    )
    answer("chat", "摘要保留了早期目标")
    assert h.host_busy()
    messages = conversation(request(), "messages")
    assert (
        len(messages) == 10
        and messages[1]["content"] == "q20"
        and messages[-1]["content"] == "q24"
    )
    answer("chat", "a24")
    assert h.host_count() == 48

    # Byte pressure can trigger compression long before the number-of-turns limit.
    send(h, "/new")
    for i in range(3):
        send(h, f"long-{i}")
        assert request()["messages"][-1]["content"] == f"long-{i}"
        answer("chat", str(i) * 12288)
    send(h, "pending")
    original = request()
    assert original["messages"][0]["role"] == "system"
    error = b"HTTP/1.1 503 Unavailable\r\n\r\n"
    for delay in (100, 200, 400, 800, 1600):
        h.host_input(error, len(error))
        h.host_poll()
        h.host_advance(delay)
        assert request() == original
    h.host_input(error, len(error))
    h.host_poll()
    assert (
        not h.host_busy()
        and b"HTTP 503" in h.host_status()
        and b"/retry" in h.host_status()
    )
    send(h, "/retry")
    assert request() == original
    answer("chat", "较早长文摘要")
    messages = conversation(request(), "messages")
    assert (
        messages[-1]["content"] == "pending"
        and "较早长文摘要" in messages[0]["content"]
    )
    assert [m["content"] for m in messages if m["role"] == "assistant"] == [
        "1" * 12288,
        "2" * 12288,
    ]
    answer("chat", "done")
    assert not h.host_busy()
    print(
        "PASS: shared GUI/CLI slash commands, UTF-8 pinned context, both summary protocols, rolling/manual/automatic compression, failed-summary rollback and retry."
    )
