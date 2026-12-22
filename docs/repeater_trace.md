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
