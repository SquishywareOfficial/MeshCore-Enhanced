# Passive repeater trace monitoring (TRACE1)

Available on Enhanced Xiao_S3_WIO_repeater (128 records) and Xiao_nrf52_repeater (64 records). Monitoring starts off at each boot. Only USB console and authenticated repeater administrator commands can access this interface. Monitoring initiates no RF packets.

Use these commands in the remote admin CLI:

- `trace.capabilities` — version, capacity and randomly generated boot identifier.
- `trace.monitor on` — start a new capture window, replacing the previous buffer. Repeating on during a capture does not clear it.
- `trace.monitor off` — stop recording, retain results.
- `trace.monitor` — status including boot, on, since, ended, now, oldest, next and dropped. Times are milliseconds since boot modulo 2^32. Since/ended delimit the capture window; ended=0 while recording. A reboot, new capture or clear invalidates coverage of earlier times.
- `trace.find 12345678` — retrieve the oldest retained record matching the eight-digit hexadecimal TRACE tag.
- `trace.find 12345678 00000002` — retrieve the next matching record at or after the supplied cursor.
- `trace.clear` — discard the in-memory buffer and eviction count.

One line per record:

```
TRACE1 BOOT SEQUENCE NEXT TICK HASH WIDTH POSITION HOPS EVENT SNR RSSI
```

BOOT, SEQUENCE and NEXT are eight-digit hexadecimal. HASH is the first eight SHA-256 bytes of the entire immutable TRACE payload, including its tag, auth field, flags and ordered hop hashes, hex-encoded in byte order. Compare with Python hashlib.sha256(body).hexdigest()[:16]. Different routes with the same tag are returned separately, so the consumer must match HASH. WIDTH is bytes per hop. POSITION is the number of accumulated SNR bytes. HOPS is the total hop count. TICK is unsigned monotonic milliseconds. EVENT is a decimal bitmask:

| Bit value | Event |
|---|---|
| 1 | Received a valid TRACE |
| 2 | Local identity matched the next route hash |
| 4 | Mesh returned a retransmission action |
| 8 | Radio reported completed local transmission |
| 16 | Dispatcher reported TX failure |

For received records, SNR is signed quarter-dB and RSSI signed whole dBm. Transmit records have no measurement; both fields are zero. Position for transmit records is after any local relay appended its SNR. The forwarding flag is an action decision, while completed transmission is separately recorded by the dispatcher. A completed transmit does not prove remote reception.

A page with no remaining match returns TRACE1 end boot=... next=... . An overwritten or otherwise unavailable cursor returns TRACE1 expired boot=... oldest=... . Compare boot and coverage before paging. Multiple records for the same tag can be repeated receptions or revisits; use position and event mask. Lost, overwritten or absent records cannot identify a failed link. TRACE packet tags and hashes are unauthenticated radio evidence and can be spoofed. Retrieve only during an authorised diagnostic session. The feature has no persistent storage and no transmit scheduling yet.

## Repeater-originated single traces (TRACE2)

The same two Enhanced XIAO repeater targets expose `single=2 width=2 maxhops=63`
in `trace.capabilities`. The existing admin/USB CLI permission applies.
The controller uses the boot ID from this response and a monotonically increasing
nonzero eight-digit hexadecimal request ID for each job. All administrators share
one job slot. Call `trace.status` without arguments to obtain the current ID.
After a reboot, obtain the new boot ID and explicitly prepare a new job.

Example for a repeater to send through relay 2222, turn at 3333 and return
through 4444 (the originating repeater must not be included in the route).
Here the boot ID is 12345678.

```
trace.prepare 12345678 00000001 1 1 30000
trace.route 12345678 00000001 0 222233334444
trace.start 12345678 00000001
trace.status 12345678 00000001
trace.result 12345678 00000001 0
```

Prepare arguments after the request ID are the number of outbound relays
before the turnaround, number of homeward relays after the turnaround, and
timeout in milliseconds (5000–120000). Zero relays on either leg is permitted.
Upload accepts the decimal hop offset and contiguous four-digit hexadecimal
hashes in wire order. For long paths upload chunks of at most 24 hashes,
resuming at the next offset. The total must be 1–63 hops and the source hash
must not appear. Each individual leg including the turnaround must be
loop-free. Reuse across opposite legs is allowed. The firmware rejects
ambiguous hashes among its known immediate repeater neighbours. The
controller is responsible for checking wider contact knowledge and for choosing
the route. Admission reserves three free pool packets for other traffic after
allocating the diagnostic packet.

The boot and increasing request IDs make exact retries safe. Repeated prepare
must specify the same counts and timeout. Already uploaded bytes must match.
Repeated start never retransmits. A higher request ID replaces the previous
terminal result once the previous probe has returned or reached its deadline.
Preparation expires after 120 seconds. Keep the boot ID and request ID for
the entire operation. A lost admin reply is handled by querying status or
reissuing the exact same command, with a fresh normal CLI timestamp.

Status format (order fixed):

```
TRACE2 BOOT ID STATE tag=TAG auth=AUTH out=N home=N loaded=N sent=N result=N
```

States: idle, prepared, queued, sent, returned, timeout, cancelled, tx_failed,
refused, expired. Sent indicates confirmed local radio completion. Refused
includes insufficient packet capacity, known ambiguous neighbour hashes or
queue rejection. Poll status until terminal. Packets use the standard TRACE
packet type, width mode 1, random 32-bit tag and auth fields and the exact
uploaded path. No airtime is consumed until start, apart from management
traffic. The radio dispatcher still regulates airtime and channel access.

`trace.cancel BOOT ID` cancels a prepared or outstanding job. The firmware
removes an unsent packet from its outbound queue; an already transmitting
packet cannot be recalled. The original timeout also bounds how long an unsent
probe can stay queued. Cancellation after transmission retains the slot until
the response or original deadline. A later, exact return for the retained job
sets result=1 without changing timeout/cancelled status. A timeout cannot
prove where a packet stopped or prevent that packet propagating later.

Result uses hop-index offset and returns at most 24 signed quarter-dB samples.

```
TRACE2 result BOOT ID STATE OFFSET NEXT QUEUE_MS RETURN_MS HEX_SNRS
```

Queue time is from enqueue to local TX completion, return time is from local
TX completion to reception at the origin. HEX_SNRS is two hexadecimal digits
per signed byte, in the order of all relays followed by the final origin
reception. NEXT is the next sample index; the final value is hops+1.
Use status if result=0. Tag, auth, flags, exact path bytes, complete hop count
and prior local transmission are required for acceptance. TRACE traffic can
still be spoofed by a radio observer. Results and request IDs are RAM-only.
Fetch the complete result before replacing it. Sample times use a monotonic clock.

## Finite repeater-originated batches (TRACE3)

Capabilities include `batch=3 maxtrials=32`. Prepare and upload a single
immutable route with TRACE2, then configure a batch before starting it:

```
trace.prepare 12345678 00000002 1 1 30000
trace.route 12345678 00000002 0 222233334444
trace.batch 12345678 00000002 12 60000 900000 12000 48000 3500
trace.start 12345678 00000002
trace.batch.status 12345678 00000002
trace.batch.result 12345678 00000002 0 0
trace.cancel 12345678 00000002
```

Batch parameters are count (1–32), minimum gap in milliseconds from the
previous local TX completion (5000–21600000), relative deadline in milliseconds
from start (at least trial timeout, at most six hours), turnaround airtime
budget in ms, cumulative source/relay airtime budget in ms, minimum measured
battery voltage in mV (3000–4200). Controller should choose the gap according
to channel load and local operating requirements. The scheduler conservatively
charges the estimated maximum packet airtime at the configured LoRa parameters
once for the turnaround and once for each on-wire transmission. This includes
attempts that fail or time out. Management and normal repeater traffic are
governed by the ordinary dispatcher; the controller must budget those
separately. A scheduler does not launch control probes or retries implicitly.

An unavailable battery reading (zero) permits the batch. A measured reading
below the configured cutoff stops it. Busy receive state, pending outbound
traffic or fewer than four free packets defers admission. If there is no
remaining time for a full attempt, the batch stops. The ordinary dispatcher
controls transmission and continues processing normal traffic. No additional
job can be started until the current job is finished or cancelled.

`trace.batch.status` with optional boot and request ID returns:

```
TRACE3 BOOT ID running|stopped COMPLETED/REQUESTED NEXT_MS ELAPSED_MS TARGET_MS/BUDGET TOTAL_MS/BUDGET REASON
```

NEXT_MS is the remaining minimum gap, zero when due or waiting on another
condition. REASON is none, complete, deadline, battery, budget, cancelled,
refused or tx_failed. A stopped batch will never restart from a duplicate
request. The 32 trial slots are retained until a new request replaces them.
No results are silently evicted within a batch. Each result is zero-indexed,
with the same SNR paging as TRACE2:

```
TRACE3 result BOOT ID INDEX STATE TAG AUTH OFFSET NEXT SENT QUEUE_MS RETURN_MS HEX_SNRS
```

For trials with no received result, NEXT=0 and HEX_SNRS is a dash. SENT
indicates confirmed local TX completion. A later matching return can update
the original trial's samples and timing without rewriting its terminal state.
If polling after the deadline, query all completed results before permitting
another administrator to prepare a new job. Results and schedules disappear
on reboot. The controller must treat interrupted or overwritten runs as
incomplete and must never automatically restart an old job.
