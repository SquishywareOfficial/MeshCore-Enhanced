# USB room bot firmware interface

MeshCore Enhanced room firmware exposes a direct USB interface for a connected
Raspberry Pi or computer to read room posts and publish replies. No extra
companion radio is required. Replies use the room server's identity and normal
encrypted delivery to its members. This interface is unavailable over RF or
Ethernet administration and is not the companion binary protocol.

The host-side Python client, sample bot, tests and setup instructions have moved
to the standalone **MeshCore-RoomBot** project. They are no longer shipped in
this firmware repository. The firmware USB handlers and their C++ tests remain
here. The sample bot supports `/bot ping`, `/bot help` and `/bot about`; weather
and other information services are still planned.

The protocol below is the contract for external bot clients. Update the room
with the same role without erasing data; see the
[installation guide](enhanced_builds.md).

## USB protocol v1

Commands end with CR or CRLF. Responses are ASCII JSON lines prefixed `@bot `;
ignore command echo, blank lines and ordinary diagnostic output. One request is
in flight at a time. All 64-bit sequences and request IDs are decimal strings.
Text is hex-encoded raw UTF-8 bytes, preserving quotes, newlines and non-ASCII
text without allowing it to become a console command.

| Command | Response |
| --- | --- |
| `bot.info` | `type=info`, `api=1`, full `room_key`, count, oldest/latest/high_water sequences, page/text limits |
| `bot.read <after> [limit]` | Zero to eight `type=post` rows, followed by one `type=end` page receipt |
| `bot.post <request-id> <text-hex>` | `type=posted`, matching request ID, committed sequence/timestamp and duplicate flag |

`bot.read` selects sequence **greater than** `after`, oldest first. The default
limit is four; accepted limits are 1..8. Each post includes full `author`,
`sequence`, server `timestamp`, `sender_timestamp`, `kind` and `text_hex`. The
end row includes `after`, `next`, `oldest`, `latest`, `high_water`, `count`, `gap`
and `more`. A page is valid only after its end receipt; discard a partial page
after timeout/error. Read-only polling never advances a room member's cursor.

`high_water` includes reserved sequence gaps; it may exceed the newest retained
post. A cursor above it is rejected. A gap indicates a cursor before the oldest
retained sequence minus one; sequence reservations can also create holes, so a
gap is conservative. Sequence IDs identify progress; timestamps are not relied
on for USB resume. They may be logical monotonic room timestamps when RTC time
has not been set.

Request IDs are nonzero unsigned 32-bit integers; text is 1..151 bytes without
NUL. The Python client allocates a random request ID and persists it before
sending. Bot submissions reuse the existing kind=0 room-author record, with
`sender_timestamp` holding the request ID. They remain readable by earlier
history firmware; there is no schema migration. Human `room.post` system records
still use kind=1. The worker ignores both by checking kind/full author.

Errors have `type=error` and an `error` string. Oversized/invalid input is discarded
through its line ending; it cannot execute a truncated command. Every page is
bounded and the radio loop runs between commands. USB output failure omits a
successful terminal response; the host retains pending work for retry.

Direct USB is an administrative connection and can read all retained posts.
Bot reads/posts are unavailable to RF/Ethernet CLI, including authenticated
radio admins. Ordinary command-looking guest posts remain plain room messages.
Existing history access/encryption and plaintext-at-rest limitations still apply.

## Verification

Firmware tests cover paging, retention gaps, maximum/control/Unicode text,
invalid inputs, storage faults, lost receipts, durable duplicates, and bounded
line parsing. Python tests cover default/replay resume, identity/rollback/gap
checks, lost receipts, transactional outbox, callback failures, reply ordering,
rate limiting and fragmented serial responses. Physical verification results
are recorded separately; software tests do not prove phone display or hardware
power interruption during writes.

Physical USB checks on the connected XIAO S3 room (`v1.17.1-sq5-bot`) preserved
identity/settings and all 204 existing posts, including the ordered 200-post
catch-up batch. A single labelled 151-byte bot post was read back byte-for-byte;
exact retries before and after soft reboot returned that same post (205 total).
The host's saved cursor resumed and ignored its own reply. Oversized input was
rejected without changing history. Hardware testing found the default 256-byte
ESP32-S3 USB RX buffer was too small for hex submissions; this build explicitly
allocates and checks a 1,024-byte buffer before starting serial.

These checks used the Python client on Windows. A subsequent real member's
`/ping` through the phone app produced `[SquishyBot] pong`; the companion
acknowledged it and the user confirmed it appeared in the room chat. Execution
on an actual Raspberry Pi remains unverified.

The original phone acceptance test used the earlier `/ping` spelling. Current
sample commands require `/bot ping` or `/bot help`; this change is entirely on
the computer and requires no room firmware update.

## XIAO USB reply completion

The pinned Arduino 2.x HWCDC driver can leave a final full 64-byte USB packet
pending until another write. The room uses `UsbReplyStream.h` to drain each
bounded JSON line, then wait at most 100 ms for the hardware FIFO to become
writable and flush the terminating packet. It then yields for two milliseconds
to let the legacy driver finish handling the acknowledgement before another
write. This follows [Espressif's S3 HAL
requirement](https://github.com/espressif/esp-idf/blob/master/components/esp_hal_usb/esp32s3/include/hal/usb_serial_jtag_ll.h).
The low-level step is guarded to USB-Serial/JTAG mode; it does not run for UART
or USB OTG. Setup checks an 8,192-byte transmit buffer allocation alongside the
existing 1,024-byte receive buffer and enters recovery on allocation failure.
The generic bot JSON, cursor checks and short-write failure behaviour remain
unchanged. This is an application-level adapter, not a modified toolchain cache.
