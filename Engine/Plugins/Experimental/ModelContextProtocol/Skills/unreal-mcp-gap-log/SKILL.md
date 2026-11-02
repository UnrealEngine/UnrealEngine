---
name: unreal-mcp-gap-log
description: Record a missing or broken Unreal MCP capability in the project's gap log, so the engine team can fix the most-hit gaps first.
---

# Unreal MCP gap log

When a task needs something the Unreal tools cannot do (a missing tool, a wrong result, a crash, a workaround through
Python or files), add or update one entry in `<Project>/Saved/ModelContextProtocol/Gaps/<user>.md`. Search the file first:
if the gap is there, increase its Occurrences and add what is new instead of a second entry.

Write the file with a file tool or Python (`unreal.Paths.project_saved_dir()`); create the folder if needed.

## Entry format

```markdown
## <short title>
- Status: open | worked around | fixed in <version or CL>
- Area: <toolset or engine area, e.g. EditorToolset.Level, PIE, Sequencer, MCP transport>
- Goal: <what you were trying to do, one sentence>
- Wanted: <the tool or behaviour that would have done it>
- Looked in: <toolsets, skills and docs you checked>
- Workaround: <what you did instead, or "none">
- Python: <the snippet used as a workaround, if any>
- Value: <low | medium | high, and why>
- Occurrences: <count>
```

Keep entries factual and short; never paste credentials, tokens or private data.
