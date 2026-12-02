# Model configuration and conversations

[Project home](../README.md) | [简体中文](zh-CN/chat.md)

## Connect a model service

Press **F1** to open the shell. During initial setup, the instructions stay above the command output. The example uses the Responses protocol. Substitute the URL and model ID supplied by your server. Enter the last command only if the service requires authentication.

~~~text
config endpoint https://llm.example.com/v1
config protocol responses
model your-model-id
config key YOUR_API_KEY
~~~

| Service interface | Configuration command | Example request path |
| --- | --- | --- |
| Responses (default) | `config protocol responses` | `/v1/responses` |
| Chat Completions | `config protocol chat` | `/v1/chat/completions` |

Supply a base URL or a complete request path. A host URL with an empty path defaults to `/v1`. The client preserves a custom path prefix and selects the suffix for the active protocol. The server must support streaming text responses for that protocol. For a service on the host, use an address reachable from the guest. [Network diagnostics](networking.md)

Enter `config` to reopen the guide and inspect the endpoint, protocol, model ID, key status, and save status. Use `model` to query just the model ID. The guide closes after `clear` or a completed model reply.

## Where settings are stored

The first successful write creates the ordinary directory `/data/HaloOS` on the primary FAT32 data disk. List it from any working directory to locate the profile.

~~~text
ls /data/HaloOS
~~~

Changes to the endpoint, protocol, and model ID are saved automatically to `/data/HaloOS/model.cfg`. The message `Model settings saved to /data/HaloOS/model.cfg` confirms the write. Boot with the same primary disk to restore the settings. With only the ISO attached, `config` reports that settings are in memory. Initializing a primary disk during that session allows them to be written. If a write fails, check free space and disk status, then run `config save`.

| Key operation | Result |
| --- | --- |
| `config key YOUR_API_KEY` | Sets or replaces the key and automatically saves it with the profile on a writable primary volume. The next boot restores it. Input and command echo mask the key. |
| `config key-save` | Retained for compatibility with older configurations. It requests another write of the current key. |
| `config key-clear` | Clears the active key and updates the saved profile. |

The profile stores the key in plaintext. Anyone who can read the VMDK can read it. Changing an existing endpoint's host, port, or HTTP/HTTPS scheme clears the previous key and updates the profile. Use `config` to inspect the key status and save result. If an older profile has an empty key, enter it once in this version to save it automatically.

## Use chat and the shell

F1 switches between the two interfaces. They share the conversation and active reply, and each keeps its own unsent draft. Press Enter to send in chat, or use `chat` followed by the message in the shell. F2 switches between English and Pinyin input. In Pinyin mode, type a syllable, select a character with Space or 1–5, and page through candidates with the left and right arrows. Esc dismisses active composition or stops generation. PgUp/PgDn scroll through history. `clear` clears the console while preserving the conversation.

While composing Pinyin, press Enter to insert the letters as typed. Press Enter again to send the draft or run the command. Pinyin input uses Chinese punctuation in chat and in text passed to `chat` or `/remember`. For example, comma and period enter `，` and `。`. Backslash enters `、`, and quote keys alternate between opening and closing marks. Pressing punctuation during composition commits the first candidate on the current page, then inserts the mark. Shell syntax such as paths and API URLs keeps its ASCII punctuation.

Type `/` to open the chat command list. Type to filter it, use the up and down arrows to select, Tab to complete, and Enter to execute. To send literal text beginning with a slash, such as `/data`, enter `//data`.

| Command | Purpose |
| --- | --- |
| `/help [COMMAND]`, `/context` | List chat commands, show help for one command such as `/help /retry`, or inspect pinned information, the summary, retained turns, and UTF-8 byte use. PgUp/PgDn scroll the panel and Esc closes it. |
| `/remember TEXT`, `/forget` | Append verbatim background or clear the pinned information. Text already present in conversation turns or the summary stays there. |
| `/compact` | Ask the active model to summarize older complete turns and merge the previous summary. |
| `/stop` | Cancel the active reply or summary, including a scheduled retry. |
| `/retry` | Retry the most recent failed or cancelled question or manual summary. A question keeps its place in the conversation. |
| `/skills`, `/tools` | List and locate built-in or custom skills and model tools. [Extension commands](extensions.md) |
| `/new` | Clear turns, pins, summary, and extension selections while keeping the active model settings. |

If a connection drops during a reply or summary, HaloOS discards the incomplete text and resends the same request after a delay. The status line shows the retry number and wait time. After five unsuccessful retries, enter `/retry` in chat or the shell to try again. [Network retry conditions](networking.md)

## How context compression works

The display retains up to 24 recent turns. Each reply has a 16 KiB text buffer. Only successfully completed turns with answer text enter subsequent requests. Before sending, HaloOS requests a summary if there are already 24 verbatim turns or if the pins, summary, turns, enabled skill, and new prompt together exceed 32 KiB of UTF-8 text. The server applies its own token limits independently of this byte budget.

Automatic compression tries to retain the four newest turns verbatim and keeps fewer when space is tight. Summaries are limited to 3 KiB and pinned information to 2,047 bytes. Use `/remember` for names, paths, or constraints that must survive summarization exactly. A successful summary is followed by the original question. Cancellation, an empty summary, or an oversized summary preserves the original turns and previous summary. Settings can persist on disk. The conversation, pins, and summary are cleared on reboot.
