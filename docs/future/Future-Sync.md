# Sync

Written for anyone interested in where ESPuur200 is going; nothing here is built yet.

Keep the device independent of LiveSync's storage format by using a server
file interface. Before implementation, specify revision-aware writes that
reject stale updates, preserve both versions as a visible conflict, track
deletions with tombstones and make retried requests idempotent. Pending local
changes must survive resets. Define rename/move behavior and interrupted
transfer recovery. Test concurrent offline edits, edit/delete conflicts and
replayed requests before using real notes. These are planned requirements,
not features of the current simulator.
