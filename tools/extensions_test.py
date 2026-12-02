"""Exercise the extension controls and real streaming tool exchanges."""

import json


def test_extensions(h, send, take, inject, response):
    h.host_command(b"chat")
    h.host_command(b"config endpoint http://fixture.local/v1")
    headers = b"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n\r\n"

    def stream(*records, start=True):
        data = headers if start else b""
        for record in records:
            text = record if isinstance(record, str) else json.dumps(record, ensure_ascii=False)
            data += b"data: " + text.encode() + b"\n\n"
        inject(h, data)
        h.host_poll()

    def request():
        data = b""
        for _ in range(64):
            h.host_poll()
            data += take(h)
            head, sep, body = data.partition(b"\r\n\r\n")
            if sep:
                length = next(
                    int(line.split(b":", 1)[1])
                    for line in head.split(b"\r\n")
                    if line.startswith(b"Content-Length:")
                )
                if len(body) == length:
                    return json.loads(body)
        raise AssertionError("missing HTTP request")

    send(h, "/skills")
    panel = h.host_panel().decode()
    assert "内置" in panel and "explain" in panel and "自定义" in panel
    h.host_key(27)
    send(h, "/tools")
    panel = h.host_panel().decode()
    assert "内置" in panel and "halo_version" in panel and "自定义" in panel
    assert "auto (只读 halo_command)" in panel
    h.host_key(27)
    send(h, "/tool custom nonexistent")
    assert "读取自定义扩展失败" in h.host_status().decode()

    for mode in ("responses", "chat"):
        h.host_command(("config protocol " + mode).encode())
        send(h, "/new")
        send(h, "/skill builtin explain")
        send(h, "/tool builtin text_info")
        send(h, "Count unicode")
        first = request()
        function = first["tools"][0]
        if mode == "responses":
            assert "解释概念" in first["instructions"] and not first["store"]
            assert first["parallel_tool_calls"] is False
        else:
            assert "解释概念" in first["messages"][0]["content"]
            function = function["function"]
        assert function["name"] == "text_info"
        assert function["parameters"]["required"] == ["input"]
        arguments = json.dumps({"input": "Halo你好😀"}, ensure_ascii=False)
        call_id = "call_fixture"
        if mode == "responses":
            item = {
                "type": "function_call",
                "id": "fc_fixture",
                "call_id": call_id,
                "name": "text_info",
                "arguments": arguments,
            }
            reasoning = {"type": "reasoning", "id": "rs_fixture", "encrypted_content": "opaque"}
            stream(
                {"type": "response.output_item.done", "item": reasoning},
                {"type": "response.output_item.done", "item": item},
            )
            assert h.host_busy() and not take(h)
            stream(
                {"type": "response.completed", "response": {"output": [reasoning, item]}},
                start=False,
            )
        else:
            initial = {
                "index": 0,
                "id": call_id,
                "type": "function",
                "function": {"name": "text_info", "arguments": arguments[:10]},
            }
            tail = {"index": 0, "function": {"arguments": arguments[10:]}}
            stream(
                {"choices": [{"delta": {"tool_calls": [], "reasoning_content": None}}]},
                {"choices": [{"delta": {"reasoning_content": "fixture thought"}}]},
                {"choices": [{"delta": {"tool_calls": [initial]}}]},
                {"choices": [{"delta": {"tool_calls": [tail]}}]},
                {"choices": [{"delta": {}, "finish_reason": "tool_calls"}]},
            )
            assert h.host_busy() and not take(h)
            stream("[DONE]", start=False)
        follow = request()
        assert follow["tool_choice"] == "none"
        if mode == "responses":
            assert follow["input"][-3] == reasoning
            assert follow["input"][-2]["arguments"] == arguments
            result = follow["input"][-1]
            assert result == {
                "type": "function_call_output",
                "call_id": call_id,
                "output": "Unicode code points: 7; UTF-8 bytes: 14",
            }
        else:
            assistant, result = follow["messages"][-2:]
            assert assistant["reasoning_content"] == "fixture thought"
            assert assistant["tool_calls"][0]["function"]["arguments"] == arguments
            assert result == {
                "role": "tool",
                "tool_call_id": call_id,
                "content": "Unicode code points: 7; UTF-8 bytes: 14",
            }
        # Reconnecting the follow-up replays its already computed result.
        h.host_input(None, 0)
        h.host_poll()
        h.host_advance(100)
        assert request() == follow
        inject(h, response(mode))
        h.host_poll()
        assert not h.host_busy() and h.host_count() == 2
        assert h.host_text().decode() == "你好，Halo！"

        send(h, "/tool off")
        send(h, "/skill off")
        send(h, "/new")
        send(h, "Extensions disabled")
        final = request()
        assert "tools" not in final and "instructions" not in final
        if mode == "responses":
            stream({"type": "response.output_item.added", "item": {"type": "function_call"}})
        else:
            stream({"choices": [{"delta": {"tool_calls": [initial]}}]})
        assert not h.host_busy() and b"unexpected local tool call" in h.host_status()
        assert not take(h)
    send(h, "/tool builtin halo_version")
    send(h, "Try undeclared tool")
    request()
    stream(
        {"choices": [{"delta": {"tool_calls": [{
            "index": 0, "id": "bad", "function": {"name": "text_info", "arguments": "{}"},
        }]}, "finish_reason": "tool_calls"}]},
        "[DONE]",
    )
    assert not h.host_busy() and b"not enabled" in h.host_status() and not take(h)
    send(h, "/new")
    send(h, "/skill auto")
    for mode in ("responses", "chat"):
        h.host_command(("config protocol " + mode).encode())
        send(h, "What files are on my computer?")
        first = request()
        arguments = json.dumps({"input": "ls"})
        if mode == "responses":
            reference = first["instructions"]
            function = first["tools"][0]
            item = {
                "type": "function_call", "id": "fc_command", "call_id": "call_command",
                "name": "halo_command", "arguments": arguments,
            }
            stream(
                {"type": "response.output_item.done", "item": item},
                {"type": "response.completed", "response": {"output": [item]}},
            )
        else:
            reference = first["messages"][0]["content"]
            function = first["tools"][0]["function"]
            stream(
                {"choices": [{"delta": {"tool_calls": [{
                    "index": 0, "id": "call_command", "type": "function",
                    "function": {"name": "halo_command", "arguments": arguments},
                }]}, "finish_reason": "tool_calls"}]},
                "[DONE]",
            )
        assert function["name"] == "halo_command"
        assert "HaloOS guest" in reference and "call halo_command with ls" in reference
        assert "read-only" in function["description"]
        assert h.host_busy() and not take(h)
        h.host_pump_storage()
        follow = request()
        assert follow["tool_choice"] == "none"
        result = follow["input"][-1] if mode == "responses" else follow["messages"][-1]
        output = result.get("output", result.get("content", ""))
        assert output.startswith("Directory: /sys/bin (no mounted data disk)\n")
        assert "version.hpx\n" in output
        assert result.get("call_id", result.get("tool_call_id")) == "call_command"
        h.host_input(None, 0)
        h.host_poll()
        h.host_advance(100)
        assert request() == follow
        inject(h, response(mode))
        h.host_poll()
        assert not h.host_busy()
        send(h, "/new")
    print("PASS: extension catalogs, command execution, both tool protocols, replay and authorization.")
