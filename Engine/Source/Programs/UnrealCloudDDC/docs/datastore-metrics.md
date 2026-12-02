# DataStore metric inventory

DataStore metrics are exported when `OpenTelemetry.Enabled` is enabled; DataStore tracing is optional.

Remote tables do not own local partitions. A worker using remote Blob, Ref, and Cid tables still owns its local ImportReceipt bookkeeping table. Replication and caller-operation metrics remain useful on these workers; local storage measurements describe the tables the process owns. The OpenTelemetry provider subscribes to the UnrealCloudDDC and DataStore meters.

## Replication and operations

| Instrument | Meaning |
|---|---|
| `datastore-replication.attempts` | Replication activity and attempted segment visits. |
| `datastore-replication.completed` | Successfully completed imports or seed copies, including merges through remote tables. |
| `datastore-replication.merge.records` | Acknowledged record merges by `outcome`: `inserted`, `updated`, `noop`, or `changed` when an older remote API cannot distinguish insertion from update. |
| `datastore-replication.inventory-age` | Freshness of the replication inventory. |
| `datastore-replication.inventory-coverage` | Completeness of the replication inventory. |
| `datastore-replication.oldest-outstanding-age` | Age of known replication backlog. |
| `datastore.operation.duration` | Caller latency and throughput, including `datastore.remote.*` operations. Existing operation tags also distinguish receipt and background work; these timings do not imply data residency. |

### Merge outcomes

`datastore-replication.merge.records` is a counter with unit `{record}` for Merge-mode replication, including remote-table workers.

The merge-record counter has `replicator`, `namespace`, `datastore.table_type`, `keyspace`, and `outcome` tags; it deliberately excludes prefixes, keys, and segment IDs. `inserted` means neither resident nor recent state existed, while `updated` includes metadata changes and replacing a retained tombstone. `noop` means the record required no write. With an older remote API, `changed` reports an acknowledged write whose insertion/update classification is unavailable.

Records count immediately after acknowledgement, even if a later record or the completion receipt fails. Retries can count the same record again, so these are operations, not distinct records. Failed or canceled merges have no successful outcome, even if a write happened before acknowledgement was lost. Receipt hits and Seed copies produce no merge-record measurements.

The native merge response retains `changed` and adds an optional parallel `inserted` array so older clients remain compatible.

## Local storage and maintenance

Each name below is a separate instrument. These describe local storage, including ImportReceipt bookkeeping where applicable.

### Partitions

Local logical size, engine selection, loading and hydration waits.

- `datastore.partition.engine`
- `datastore.partition.hydration.slow_waits`
- `datastore.partition.hydration.wait.duration`
- `datastore.partition.hydration.waits`
- `datastore.partition.load.duration`
- `datastore.partition.load.entries`
- `datastore.partition.load.segments_skipped`
- `datastore.partition.size`

### Block storage

Local memory, disk, cache, admission, queues and reader handoffs.

- `datastore.block.active_work`
- `datastore.block.admission`
- `datastore.block.backlog`
- `datastore.block.construction.waiting`
- `datastore.block.handoff.awaiting_capture`
- `datastore.block.handoff.count`
- `datastore.block.handoff.readers`
- `datastore.block.handoff.wait`
- `datastore.block.live.bytes`
- `datastore.block.maintenance.denials`
- `datastore.block.metadata.estimated_bytes`
- `datastore.block.obsolete.bytes`
- `datastore.block.packed.bytes`
- `datastore.block.payload.cache_bytes`
- `datastore.block.payload.cache_hits`
- `datastore.block.payload.disk_bytes`
- `datastore.block.payload.errors`
- `datastore.block.payload.read_buffer_bytes`
- `datastore.block.payload.read_bytes`
- `datastore.block.payload.read_duration`
- `datastore.block.payload.read_requests`
- `datastore.block.payload.pending_reservations`: pending unique producers, not joined consumers.
- `datastore.block.payload.active_reservations`: admitted producers, including completed results retained through the last consumer copy or abandoned I/O still running.
- `datastore.block.payload.admission_duration`: seconds per producer, including canceled waits; `outcome` is `granted`, `canceled` or `error`.
- `datastore.block.payload.io_duration`: seconds per producer file read and integrity validation, excluding admission and consumer copies; `outcome` is `success`, `canceled` or `error`. Cache rechecks that avoid I/O do not record this histogram.
- `datastore.block.pending.age`
- `datastore.block.pending.bytes`
- `datastore.block.pending.entries`
- `datastore.block.queue.items`
- `datastore.block.queue.wait`
- `datastore.block.reserved.bytes`
- `datastore.block.reserved.entries`
- `datastore.block.resident_payload_bytes`
- `datastore.block.retired`
- `datastore.block.retry`
- `datastore.block.scratch`
- `datastore.block.stores`

The producer timing histograms use explicit boundaries from 0.0001 seconds through 3600 seconds. Values and bucket boundaries are seconds, not milliseconds; retain the instrument unit when configuring backend queries. The existing `read_duration` remains end-to-end per uncached consumer, including admission and copies; joining a producer does not duplicate its admission/I/O samples.

### Block maintenance work

Local bytes copied and maintenance duration.

- `jupiter.datastore.block.copied_bytes`
- `jupiter.datastore.block.duration`

### Rebuild backlog

Local partitions awaiting rebuild.

- `datastore.rebuild.pending_age`
- `datastore.rebuild.pending_segments`

### Disk rebuild work

Local replay staging and packing.

- `jupiter.datastore.rebuild.packing_duration`
- `jupiter.datastore.rebuild.spool_bytes`
- `jupiter.datastore.rebuild.staging_duration`
- `jupiter.datastore.rebuild.surviving_payload_bytes`

### Scheduled maintenance

Maintenance outcomes for local partitions.

- `datastore.maintenance.outcome`

### Replay

Local incremental replay work.

- `datastore.replay.active`
- `datastore.replay.passes`
- `datastore.replay.records`
- `datastore.replay.requests`
- `datastore.replay.stage.duration`

### Read refresh

Local background read-refresh work.

- `datastore.refresh.abandoned`
- `datastore.refresh.active`
- `datastore.refresh.attempt_duration`
- `datastore.refresh.completion_latency`
- `datastore.refresh.failures`
- `datastore.refresh.oldest_age`
- `datastore.refresh.pending`
- `datastore.refresh.rejected`
- `datastore.refresh.retries`

### Startup

Local storage startup and hydration.

- `datastore.startup.count`
- `datastore.startup.duration`
- `datastore.startup.reconcile.duration`

### Reconciliation

Local log reconciliation and hydration.

- `datastore.reconcile.duration`
- `datastore.reconcile.hydrated_prefixes`
- `datastore.reconcile.hydration_failures`

### Speculative hydration

Local partition preloading.

- `datastore.speculative_hydration.active`
- `datastore.speculative_hydration.completed`
- `datastore.speculative_hydration.duration`
- `datastore.speculative_hydration.failures`
- `datastore.speculative_hydration.pending`
- `datastore.speculative_hydration.post_ready.total_duration`
- `datastore.speculative_hydration.selected`

### Log flushing

Local log flush attempts and scheduler timing.

- `datastore.flush.log_attempts`
- `datastore.flush.sweep.age`
- `datastore.flush.sweep.duration`
- `datastore.flush.sweep.start_gap`

### Retention

Local log retention scheduler timing.

- `datastore.retention.sweep.age`
- `datastore.retention.sweep.duration`
- `datastore.retention.sweep.start_gap`
