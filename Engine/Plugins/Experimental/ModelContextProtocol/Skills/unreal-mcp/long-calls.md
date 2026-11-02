# Long calls

Some clients background or abandon a call after a timeout (Claude Code: about 120 s). For a call that may run longer
(Live Coding builds, large Python scripts, asset scans, automation runs), run it as a job:

1. `start_job` with call_tool's arguments (`toolset_name`, `tool_name`, `arguments`): it returns `job_id` at once.
2. `wait_job {"job_id": ..., "timeout_seconds": 60, "output_offset": <output_next_offset of the last answer>}` waits at
   most 100 s and returns the status (`running`, `succeeded`, `failed`, `cancelled`), the output printed since the offset,
   `progress`/`total`/`message` when the tool reports them, and, when finished, the tool's `result`. A job still running
   is not an error: call `wait_job` again.
3. `cancel_job` asks the tool to stop (an `execute_python` script gets `CancelledError` at its next `await`);
   `get_job` reports `cancelled`. `list_jobs` shows this editor's jobs (finished ones are kept 30 minutes).

Job ids are not bound to a session, so they survive a reconnect, but not an editor restart.

- `execute_python` streams what the script prints into the job's output. Write long scripts with `await asyncio.sleep(...)`
  or other awaits between steps (`time.sleep` is refused): the editor, the server and `cancel_job` only run while the
  script awaits.
- Python tools can report more: `toolset_registry.report_output(text)` and
  `toolset_registry.report_progress(progress, total, message)` (no effect outside a job).
- Without jobs: send a `progressToken` in `_meta` and the server streams `notifications/progress` heartbeats; cancel with
  `notifications/cancelled`.
- Do not sleep-poll marker files written by a script: you lose the result and the cancel path.
