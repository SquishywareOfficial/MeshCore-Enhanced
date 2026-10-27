# Automatic room member names (SQ8)

Room messages and login requests carry a public key but no phone display name.
SQ8 captures the name in a companion's signature-verified advertisement and
exposes it to the USB bot. Once learned, a member such as GBYBBY can be selected
by name, with no public-key copy/paste or self-registration command.

The room must actually receive an advertisement. Sending a room message alone
cannot reveal a name. A remote user's zero-hop advert may not reach the room;
ask them to send a flood advert if their name is still unknown. A nickname set
only in somebody else's phone contacts is not necessarily the advertised name. The
over-the-air name can also be shorter than the configured name when an advert
uses space for location/features.

Implementation and bounds:

- `MyMesh::onAdvertRecv` runs after Mesh signature verification. It checks the
  companion type, advert length/flags, UTF-8 name and control characters.
- Sixteen pre-login candidates live only in RAM for 30 minutes, with unsigned
  millis rollover handling. Unknown nodes never write name records to flash.
- Known members' full keys/names/timestamps use independent room-bound alternating
  CRC-checked `/rhn_a` and `/rhn_b` snapshots (at most 256 names, 34,944 bytes total).
  This adds at most 17,408 bytes of cache allocation plus the bounded candidates.
  Unchanged names do not rewrite flash; older/same signed advert timestamps are
  ignored. Changed names preserve their signed timestamp across reboot. A
  companion clock rollback can therefore postpone a name change until its
  adverts pass the previous timestamp, like standard companion contact handling.
- Manual `/rha_*` aliases, member permissions and `/rhm_*` delivery records remain
  separate. Names belonging to forgotten members can be reclaimed when full.
  Optional name-store failure does not prevent room login/history or key lookup.
- `bot.info` retains API 1 and adds `member_names: true`. `bot.users PAGE` returns
  one bounded `@bot` JSON row with key, manual alias, UTF-8 name as hex, page/total
  and a combined member/alias/name revision. This is USB-only and read-only.
  Existing `chat users` and older bot commands are unchanged.
- The updated bot prefers explicit operator aliases; otherwise it resolves learned
  names case-insensitively. Two learned matches are ambiguous, never first-match.
  Full keys always remain exact selectors. Names never grant admin authority.
  An ordinary user can choose the same advertised name as someone else, so names
  are convenient labels, not proof of a person's real-world identity.

Update the room application without erasing data, and use the updated RoomBot.
No companion firmware or mobile-app change is needed. New caches start empty;
prior messages cannot reconstruct names that were never saved. No registration
or discovery chatter is automatically posted into the room. The Python bot
retains the legacy key/manual-alias directory on firmware without this capability.
