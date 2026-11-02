# Several editors, restarts

- **Find the editor.** Every process whose MCP server listens writes an instance record:
  `%LOCALAPPDATA%\UnrealEngine\Instances\<pid>.json` (machine-wide) and `<Project>/Saved/ModelContextProtocol/instance.json`
  (pid, project, `mcpUrl`, ports, `tokenRequired`, `tokenFile`, `readOnly`, start time). A clean quit removes them.
  `python Extras/Tools/ue_mcp_instances.py list [--project <name or .uproject>]` lists the live ones;
  `... wait --project <...>` waits until the project's server answers and prints its record.
- **Check who answers.** Every `initialize` result carries `_meta["com.epicgames.unrealengine/instance"]`: process id,
  engine version, branch, changelist, project. Check it before writing anything.
- **Several editors on one machine.** Give each its own port: `-ModelContextProtocolPort=<port>`, or
  `-ModelContextProtocolPort=auto` (the first free port in 8200-8499 from a base derived from the project path; the record
  says which one it got). A second editor on a port that is taken logs "MCP server listener could not start on port ...".
- **The stdio bridge.** `python Extras/Tools/ue_mcp_bridge.py --project <.uproject>` (or `--url`) is a stdio MCP server
  that finds the editor in the registry, sends the token from the record's token file and keeps your session across
  restarts. It adds `list_instances` and `select_instance {"pid": N}` to switch between editors. The editor writes this
  entry itself into the client files (`ModelContextProtocol.GenerateClientConfig`) when its server needs the token.
- **Restart.** `restart_editor` (optional `extra_args`) restarts the editor with the same command line. The new process
  writes a new record (new pid, usually the same port). Without the bridge, wait for the record and send `initialize`
  again; jobs and sessions of the old process are gone. The token stays the same (one per project).
- **Quit** an editor you started cleanly (`QUIT_EDITOR`, `unreal.SystemLibrary.quit_editor()`), never by killing its
  process tree: the editor may own a shared zenserver.
