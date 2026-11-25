# UGS Customizations

Eight additions to UnrealGameSync, documented together because they share a build:

| Feature | Where it shows up |
|---|---|
| [Bisect button](#bisect-button) | **Bisect** link in the Programs status line |
| [Suggested GPU driver versions](#suggested-gpu-driver-versions) | Bottom of the Windows group in the **SDK Info** window |
| [Custom tab labels](#custom-tab-labels) | Right-click a tab > **Labels > Custom...** |
| [Remembered log panel height](#remembered-log-panel-height) | The **Log** splitter at the bottom of a workspace tab |
| [Log filtering and log menu](#log-filtering-and-log-menu) | The button at the right of the **Log** bar, or right-click the log |
| [Import / export of editor arguments](#import--export-of-editor-arguments) | **Import...** / **Export...** in the command line arguments dialog |
| [Functionality column](#functionality-column) | Second column in the command line arguments dialog |
| [Confirm before closing a workspace](#confirm-before-closing-a-workspace) | **Options > Application Settings > Tabs** |

[Building and running locally](#building-and-running-locally) and [troubleshooting](#troubleshooting)
are shared across all eight and covered once at the end.

---

# Bisect Button

Gives you a guided binary search for the changelist that introduced a regression.

UGS has had a bisect mode for a long time, but it was only reachable by multi-selecting changelists
and right-clicking, and it dead-ended unless you selected every changelist in the range. This
surfaces it as a button, adds a dialog for entering the range directly, and fills in the changes
between your two endpoints for you — including ones that hadn't been loaded yet when you started.

- **Bisect** link on the status panel's bottom line, next to **SDK Info**
- Prompts for a **Start Changelist** (last known good) and **End Changelist** (first known bad)
- Filters the build list down to **just that range**
- Syncs the midpoint on demand; you mark it pass or fail, and it halves the range again
- Remembers where you were across UGS restarts

Finding a regression in a 128-change range takes about 7 syncs instead of 128.

## Where to find it

The last line of the status panel, above the changelist list:

```
Unreal Editor ▾ | SDK Info | Bisect | Perforce | Visual Studio | Windows Explorer | Build Health | More... ▾
                             ^^^^^^
```

The link is hidden while a sync is in progress, along with **Unreal Editor** and **More... ▾** — the
status panel only offers actions that are safe mid-sync. It reappears when the sync finishes.

## Using it

### 1. Start a bisect

Click **Bisect**. A small dialog opens:

```
+-- Bisect Changes -------------------------+
|                                           |
|  Start Changelist:  [                 ]   |
|                                           |
|  End Changelist:    [                 ]   |
|                                           |
|                   [   Ok   ]  [ Cancel ]  |
+-------------------------------------------+
```

Hovering either label or field shows what it means:

- **Start Changelist** — *The changelist in which the build or test was passing (green)*
- **End Changelist** — *The earliest known changelist in which the build or test was failing (red)*

Order doesn't matter; if you enter them the wrong way round they're swapped for you.

### 2. The list narrows

The build list now shows only changes in your range. The endpoints are marked, and everything
between them is a candidate. The status line reads:

```
Bisecting changes between 512300 and 512400.  Sync Next | Cancel
```

### 3. Sync and test

Click **Sync Next**. UGS selects the midpoint of the remaining candidates and syncs to it. Build and
test however you normally reproduce the problem.

### 4. Mark the result

Right-click the changelist you just tested:

| Menu item | Meaning |
|---|---|
| **Pass** | The problem is *not* present here — everything at or below this CL is good |
| **Fail** | The problem *is* present here — everything at or above this CL is bad |
| **Exclude** | Skip this one (didn't build, couldn't test, unrelated breakage) |
| **Include** | Undo a previous mark and put it back in the running |

These four items only appear while bisecting. The normal **Mark Good** / **Mark Bad** / **Withdraw
Review** items are hidden, so you can't confuse a bisect verdict with a build-health review.

An excluded changelist gets a yellow **!** icon, matching the green check for **Pass** and the red
cross for **Fail**. Previously it got no icon at all, which made a skipped changelist
indistinguishable from an untested one.

### 5. Repeat

Click **Sync Next** again. The range has halved. Keep going until the status line shows two adjacent
changelists — the newer one is your culprit.

### 6. Finish

Click **Cancel** on the status line. The bisect is cleared and the full changelist list comes back.

## Reading the icons

While bisecting, the quality-icon column means something different:

| Icon | State | Meaning |
|---|---|---|
| Solid pass | `Pass` | You explicitly marked this one good |
| Solid fail | `Fail` | You explicitly marked this one bad |
| Faded pass | Implicit pass | Below the highest CL you marked `Pass`, so it's good by implication |
| Faded fail | Implicit fail | Above the lowest CL you marked `Fail`, so it's bad by implication |
| Default | Candidate | Still in the running — one of these is the culprit |
| Yellow `!` | `Exclude` | Skipped — didn't build, couldn't test, or unrelated breakage |

Only the default-icon rows are still being searched. Watching that group shrink is how you track
progress.

## Worked example

Build was green at CL 512300 and broken at CL 512400. 100 changes to check.

| Step | Action | Remaining candidates |
|---|---|---|
| 1 | Bisect 512300 → 512400 | 98 |
| 2 | Sync Next → 512350, test, mark **Fail** | 49 |
| 3 | Sync Next → 512325, test, mark **Pass** | 24 |
| 4 | Sync Next → 512337, test, mark **Fail** | 11 |
| 5 | Sync Next → 512331, test, mark **Pass** | 5 |
| 6 | Sync Next → 512334, test, mark **Fail** | 2 |
| 7 | Sync Next → 512332, test, mark **Pass** | 1 |
| 8 | Sync Next → 512333, test, mark **Fail** | 0 — **512333 is the culprit** |

## Input validation

The CL fields only accept digits:

- **Letters and punctuation can't be typed at all** — the keystroke is rejected
- **Pasted text keeps its first number**, so pasting `CL 512300` from a chat message gives `512300`,
  and `CL 512300 on Release-43.00` still gives `512300` rather than gluing the stream's digits on
- Empty fields, `0`, and values too large for a changelist number are rejected on **Ok**
- If the two numbers are wildly different lengths — say `5123` and `512400` — you get a *"one of them
  may be a typo"* prompt, because that's almost always a dropped digit. It's a warning, not a block

## Things worth knowing

**You can page further back without leaving the bisect.** UGS doesn't hold all of history — it loads
the newest few hundred changes and fetches more on demand. Your Start CL is often older than that.
The **Show more...** link at the bottom of the list works exactly as it does normally: each click
fetches another block and any of those changes that fall inside your range appear in the list. Keep
clicking and the list fills in backwards until it reaches your Start CL.

You don't have to click to get started: when you open a bisect on a range that isn't loaded, UGS
fetches history by itself until about 100 changes of your range are on screen — roughly as full as
the normal list opens. Only going deeper than that is manual.

Changes revealed this way become candidates as they appear, so **Sync Next** can bisect into them.

**Page the whole range in if you want a true binary search.** **Sync Next** picks the midpoint of the
candidates it knows about, which means the changes currently loaded. On a range of a few thousand
changes, the first midpoints sit near the newest end rather than the true middle, and **Sync Next**
disappears if you narrow into a part of the range that hasn't loaded. Clicking **Show more...** until
the list reaches your Start Changelist gives you an accurate midpoint every time. Nothing breaks if
you don't — the bisect just converges from the top instead of halving.

If fewer than two changes are loaded inside your range when you click **Ok**, nothing happens and you
get:

> There aren't enough changes loaded between X and Y to bisect. Scroll the build list down to load
> older changes, or widen the range.

This only guards the start. Once a bisect is running, **Show more...** is how you reach the rest.

**Filters still apply.** Only changes that pass your current Filter settings (type, author,
robomerge, build machine) become candidates. This is deliberate: it keeps the candidate set identical
to what you can see, so **Sync Next** never jumps to a row that isn't on screen.

**Promoted changes are hidden during a bisect.** Normally CIS-promoted changes show regardless of
filters. While bisecting they're suppressed, so the list is exactly your range and nothing else.

**Your bisect survives a restart.** State lives in the workspace, not in memory.

## Alternative entry point

The original path still works and is sometimes quicker: multi-select changelists in the build list,
right-click, and choose **Bisect these changes**. The oldest and newest of your selection become the
endpoints, and everything between them is filled in as candidates — so ctrl-clicking just two
changelists is enough, you don't have to shift-click the whole block.

## Where state is stored

```
<workspace_root>\.ugs\state.json
```

Look for the `BisectChanges` array — one entry per changelist with its `Change` number and `State`
(`Include`, `Exclude`, `Pass`, or `Fail`). It's `[]` when no bisect is running. Bisect mode is
considered active whenever that array holds two or more entries. Deleting the array by hand is
equivalent to clicking **Cancel**.

The range the build list filters on is simply the lowest and highest `Change` in that array. That's
why your typed endpoints are written in even before UGS has loaded them — they're what defines the
range. The array grows as **Show more...** reveals more of it.

---

# Suggested GPU Driver Versions

Adds a block at the bottom of the **Windows** category in the **SDK Info** window (opened via the
*SDK Info* link in the Programs status line):

```
Suggested GPU Driver version(s):
      NVIDIA - 591.86                                          [Install]
      AMD - 26.2.2                                             [Install]
            Installed: 32.0.31041.1004, dated 2026-08-17
      Intel - 32.0.101.8509                                    [Install]
```

- **Header + vendor rows** sourced live from `<workspace>/Engine/Config/BaseHardware.ini` —
  the `SuggestedDriverVersion` key in the `[GPU_NVIDIA Windows]`, `[GPU_AMD Windows]` and
  `[GPU_Intel Windows]` sections.
- **Per-stream**: each UGS tab reads its own workspace's `BaseHardware.ini`, so streams shipping
  different suggested versions show different values. The file is re-read each time the window
  opens; there is no cache.
- **Installed sub-line**, shown only for vendors whose GPU is actually present in the machine. The
  version is rendered bold and coloured green when current, red when out of date, and left
  uncoloured when UGS can't say for sure (see below). The colours come from the active theme
  (`Theme.SuccessColor` / `Theme.ErrorColor`), so they adapt to light and dark mode.
- **Install badge** on each vendor row opens that vendor's driver download page, behind a
  confirmation dialog (*"This link will redirect you to an external website."*) that shows the
  exact command about to run. That dialog is generic — it fires for any SdkInfo action whose
  program/args target an `http(s)://` URL, not just these rows.

NVIDIA's marketing version is derived from the kernel-mode driver version (last 5 digits → `NNN.NN`).
Intel states its suggested version as the full driver version, exactly as Windows reports it, so it
is compared as-is. AMD's Adrenalin marketing version is not derivable from the kernel-mode version
string, so the Installed line shows the raw driver version plus its date, and the verdict comes from
`DriverDate` versus the `<DATE` entries in `DriverDenyList`. This is why an AMD row can read
`AMD - 26.2.2` above `Installed: 32.0.31041.1004`: the first is the Adrenalin marketing version from
the INI, the second is what Windows reports. They aren't directly comparable, which is exactly why
the date is used for the verdict.

### Why some drivers get no colour

`BaseHardware.ini` pins older GPUs to older drivers. `SuggestedDriverList` and generation-specific
`DriverDenyList` entries are keyed on `AdapterGeneration` — for example NVIDIA Kepler through Volta
are suggested 475.14 or 582.28 rather than the main 591.86. UGS can't tell which generation is
installed: the engine reads that from the vendor SDKs when the renderer starts, and Windows doesn't
expose it. So the colour only claims what is true for every generation:

| Installed driver | Shown as |
|---|---|
| At or above the main suggested version | **green** — current for every card |
| Below the oldest version the INI suggests for any card | **red** — out of date for every card |
| In between | **no colour** — current for some cards, not others |

AMD follows the same rule with its date thresholds: green when newer than all of them, red only
against a threshold that applies to every card. AMD's only date rule today is generation-specific, so
an old AMD driver shows uncoloured rather than red.

## How GPUs are detected

Detection uses **`Win32_VideoController` (WMI)**, which reports only adapters that are currently
present.

It deliberately does *not* read the display adapter registry class key
(`HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-…}`) directly. That key is a driver *install
history*, not a list of installed hardware: Windows keeps subkeys for hardware that has since been
removed, and leaves duplicates behind after a driver reinstall. Reading it directly reports GPUs the
machine no longer has — a machine whose card was swapped from NVIDIA to AMD would still list the old
NVIDIA adapter, and UGS would claim an out-of-date NVIDIA driver was installed.

Because swapping GPUs is common enough (and IT may do it for you), leftover entries are detected and
noted in the UGS log rather than surfaced in the UI — they're harmless in themselves, so there's no
user-facing warning:

```
Display adapter registry entry 0000 (NVIDIA GeForce RTX 5080, driver 32.0.15.7270)
has no matching present device; ignoring it as stale.
```

Virtual and remote-desktop adapters (Parsec, RDP, etc.) don't match a known GPU vendor and are
skipped.

## Where data comes from

There is **no per-workspace user setting** for this feature. Everything is read when SDK Info opens:

| Data | Source | Notes |
|------|--------|-------|
| Suggested versions | `<workspace>/Engine/Config/BaseHardware.ini`, `SuggestedDriverVersion=` in each `[GPU_<vendor> Windows]` section | If an `;RHI` suffix is present (e.g. `"560.81;D3D12"`), the generic value without an RHI tag is preferred |
| Older-GPU pins | Same file, `+SuggestedDriverList=(DriverVersion=…, AdapterGeneration=…)` | Only the oldest pinned version is used, as the threshold for red |
| AMD deny-list thresholds | Same file, `+DriverDenyList=(DriverDate="<M-D-YYYY", …)` in `[GPU_AMD Windows]` | Entries with an `AdapterGeneration` condition can only turn the row green, never red |
| Installed GPU adapters | `Win32_VideoController` via WMI | Reads `Name`, `AdapterCompatibility`, `DriverVersion`, `DriverDate`. Vendor classified by substring match on `AdapterCompatibility` + `Name` |

Only the Windows sections are surfaced. The `BaseHardware.ini` Linux sections are ignored: the SDK
Info window is WinForms in a Windows-only assembly, so it never runs on Linux.

Vendor download URLs are hardcoded in `GpuDriverInfo.cs`, in `s_vendors`:

| Vendor | URL |
|--------|-----|
| NVIDIA | `https://www.nvidia.com/Download/index.aspx` |
| AMD    | `https://www.amd.com/en/support/download/drivers.html` |
| Intel  | `https://www.intel.com/content/www/us/en/support/detect.html` |

---

# Custom Tab Labels

Adds a fifth label type, **Custom**, to UGS tab labels — right-click a tab > **Labels > Custom...**.
A dialog opens letting you set a per-tab name and per-tab colour tint. Both are saved per workspace
and persist across restarts.

- Custom names are limited to 255 characters, truncated to 25 with an ellipsis on the tab itself;
  hovering a truncated tab shows the full name
- Custom names can include [placeholders](#placeholders) such as `{Stream}`, which expand to the
  same text the other label types show
- The colour tint is applied as a gradient on the tab background, plus a matching stripe under the
  selected tab only
- A **Reset** button next to the colour picker clears the colour back to default
- Switching to another label type (Stream, ProjectFile, etc.) reverts tabs to their default
  behaviour; custom values are preserved and restored when you switch back

## Using it

1. Right-click any open tab
2. Hover over **Labels** — **Custom...** is the fifth option
3. Click it. The dialog has a **Custom Name** field (pre-filled with the current tab name) and a
   **Recolor** row with a colour button and **Reset**
4. Type a name, click **Choose Color...**, pick a colour, click **Ok**
5. The tab shows your custom name with a coloured gradient, and a matching stripe when selected
6. Repeat on another tab to give it its own independent name and colour

The colour button doubles as the swatch: with no colour set it matches the themed input background
(the same colour as the name field beside it); once a colour is picked it fills with that colour and
displays the hex value, with black or white text chosen for contrast.

## Placeholders

A custom name can mix fixed text with these placeholders. The dialog lists them under the name field.

| # | Placeholder | Expands to | With `:short` |
|---|---|---|---|
| 1 | `{Stream}` | The stream path, such as `//Project/Main` | The last part, such as `Main` |
| 2 | `{WorkspaceName}` | The Perforce client name | The same client name |
| 3 | `{WorkspaceRoot}` | The workspace root, such as `D:\Work\MyGame` | The last folder, such as `MyGame` |
| 4 | `{ProjectFile}` | The full path of the opened project file | The file name, such as `Game.uproject` |

For example, `{WorkspaceRoot:short}: {Stream:short}` shows `MyGame: Main`, and shows
`MyGame: Release-1.0` after that workspace switches to a release stream.

- Placeholders and `:short` are case-insensitive
- An unknown placeholder or suffix stays as typed
- `{Stream}` expands to nothing in a workspace without a stream
- `{WorkspaceRoot:short}` shows the whole root, such as `D:\`, for a workspace at a drive root
- The 25-character limit applies to the expanded name; hover the tab to see the full name
- The name updates whenever the tab reopens, such as after a stream switch

## Where settings are stored

```
<workspace_root>\.ugs\settings.json
```

Look for `CustomTabName` and `CustomTabColor` (a six-digit `RRGGBB` hex string, e.g. `"0080FF"`).
They appear once you've set a name or colour. Use
`UserWorkspaceSettings.ParseCustomTabColor` / `FormatCustomTabColor` when working with that value in
code rather than converting it inline.

The `Custom` value is mirrored in the C++ `ETabLabels` enum in `Engine/Source/Programs/UGSCore/` so
the two implementations stay in sync when the setting is serialized.

---

# Remembered Log Panel Height

Drag the **Log** splitter at the bottom of a workspace tab and that height is remembered, per tab,
across restarts.

Previously the height was tracked only in memory, so every adjustment was lost on restart and the log
came back oversized.

- **Per workspace**, so tabs on different projects can each have their own height
- **Saved when a drag finishes**, not on shutdown — a `taskkill` or crash no longer loses it
- **Fixed on resize** — making the window taller gives the extra space to the build list, not the log
- A tab with no saved height opens at the designer's default until you drag it once

Note the asymmetry: log *visibility* is a global setting (`ShowLogWindow`), so showing or hiding the
log affects the whole app, while the height is per tab. Visibility behaved that way already and was
left alone.

## Where settings are stored

Alongside the custom tab values, in the per-workspace file:

```
<workspace_root>\.ugs\settings.json
```

Look for `LogWindowHeight`, an integer pixel height. Zero — or absent — means "never set".

## Implementation notes

`LogSplitContainer` exposes a `LogHeight` property. A height assigned during construction can't be
applied immediately, because the control has no real size yet and the next layout pass would
overwrite it, so the value is held in `_pendingLogHeight` and applied on the first layout large
enough to honour it, clamped between `Panel2MinSize` and the space available above `Panel1MinSize`.
A `TrackingLogHeight` guard stops `OnSplitterMoved` and `OnLayout` recomputing the height while the
control is repositioning its own splitter.

Persistence hangs off `OnLogHeightChanged`, raised from `OnMouseUp` only when the mouse-up ends a
drag rather than a click — the same `_splitterMoved` flag the caption's click-to-toggle already used.
That keeps it to one settings write per adjustment instead of one per mouse-move.

Two details are load-bearing, and the feature silently failed without them:

`FixedPanel` is set to `Panel2`. `SplitContainer` defaults to `FixedPanel.None`, which rescales both
panels proportionally on resize — so a restored height was quietly scaled away moments after being
applied, and the rescaled value was then what got saved. Each session drifted further.

`UpdateLogHeightFromSplitter` ignores any height below `Panel2MinSize`. Layout runs before the control
has a usable size, and recording a height then produced zero — which, being the "never set" sentinel,
didn't merely resize the log but discarded the saved value entirely.

---

# Log Filtering and Log Menu

Filter the log down to messages, warnings or errors, similar to Unreal Engine's log filter, and get to
the log file without hunting for it.

The button at the right of the **Log** bar now opens a menu instead of collapsing the log:

```
Minimize Log Window          (checkmark)
------------------------------
Open Log Location...
Filter Log  >  All           (checkmark while all three are on)
               -----------
               Messages      (checkmark)
               Warnings      (checkmark)
               Errors        (checkmark)
```

- **Minimize Log Window** — while ticked (the default), clicking the **Log** bar collapses and restores
  the log as before. Untick it and clicking the bar does nothing, so the log can't be collapsed by
  accident. Unticking it while the log is collapsed also opens the log, since unticking it means "keep
  this log open". The button itself always works, so this can always be changed back
- **Open Log Location...** — opens Explorer with this tab's log file selected
- **Filter Log** — show or hide each kind of line, or click **All** to turn every kind back on. The
  submenu stays open while you click, so several can be changed in one go

Right-clicking inside the log now starts with the same **Open Log Location...** and **Filter Log** items,
followed by the existing **Copy**, **Select All** and **Clear**.

What counts as a warning or an error is exactly what the log already colours: a line containing the
word `error` is red and filtered as an error, `warning` is yellow and filtered as a warning, and
everything else is a message. Filtering only changes what's shown. Every line is kept, so turning a
kind back on brings its lines back, and **Copy** copies what's on screen.

All of this is **per tab**, like the log height, and remembered across restarts. Because a filter
outlives the session, the bar reads **Log (filtered)** whenever any kind is hidden, so a filter set days
ago can't make the log look mysteriously empty.

## Where settings are stored

In the per-workspace file, alongside `LogWindowHeight`:

```
<workspace_root>\.ugs\settings.json
```

`ShowLogMessages`, `ShowLogWarnings`, `ShowLogErrors` and `AllowLogCaptionToggle`, all `true` by
default, so a workspace saved before these existed shows everything and keeps the old bar behaviour.

## Implementation notes

`LogControl` keeps every line in `_allLines` and the visible subset in `_lines`. Drawing, selection,
copy and scrolling all read `_lines` unchanged, so filtering only decides what goes into it; changing
the filter rebuilds it from `_allLines`. One `GetLineKind` classifier serves both the colouring and the
filter, so they can't disagree. `AddLogMenuItems` builds **Open Log Location...** and **Filter Log** and is
called for both menus.

`LogSplitContainer` gained `CaptionMenu`, shown when the caption's button is clicked, and
`AllowCaptionToggle`, which the bar click checks. `WorkspaceControl` builds the caption menu, inside its
`components` container so it's disposed with the tab, and handles the per-tab settings.

---

# Import / Export of Editor Arguments

Adds **Import...** and **Export...** to the right-hand button column of the **Command Line Arguments**
dialog, so an argument list can be moved between machines as a file.

Editor arguments live in UGS's own settings, which don't follow you to a reinstall or to new hardware.
Export writes the list to a `.txt` or `.md`; import reads one back and adds the arguments in bulk,
instead of retyping each one.

## Active state is not carried across

**Every imported argument arrives inactive (unticked), and export records the whole list the same way
regardless of what's currently ticked.**

This is deliberate rather than a limitation. Which arguments are useful depends on the stream and on
what's being tested — `-d3d12`/`-sm6` versus `-d3d11`/`-sm5`, raytracing on or off — so a file is
treated as a *catalogue* of arguments you want available, not a statement about which should be live.
You import the set once, then tick what the situation calls for.

## Exporting

**Export...** offers **Text file (*.txt)** or **Markdown file (*.md)**. Both are plain text written
identically — one argument per line, verbatim — so the choice is purely about where the file is going
to live. `.md` is handy if the list is kept alongside other docs.

```
# UnrealGameSync editor command line arguments
#
# One argument per line. A line is imported unless it starts with '#' or ';', so comment an
# argument out to leave it behind on the next import, and delete the marker to bring it back.
#
# Text after a trailing '#' describes what the argument does and shows in the Functionality
# column. It's documentation only and never reaches the editor command line.
#
# Everything imported arrives inactive - tick the ones you want in the Command Line Arguments
# dialog afterwards, since the useful set varies by stream and by what you're testing.

-log        # Opens the log window on launch
-fastload
-d3d12      # Force the D3D12 RHI
-sm6        # Shader model 6
```

Anything in the [Functionality column](#functionality-column) is written out as a trailing `#`
comment, aligned into a column so the file stays readable. Arguments without a description are
written bare. This is what makes a shared argument list self-documenting — see that section for how
descriptions behave in the dialog.

## Importing

**Import...** accepts `.txt` and `.md`, with an **All files** option for anything else plain text.
Arguments are inserted above the "Click to add an item..." placeholder and the list scrolls to the
last one added.

A line is either imported or it isn't — there is no third case:

| Line | Result |
|---|---|
| `-windowed` | **Imported** (inactive, like everything else) |
| `-windowed  # Runs windowed` | **Imported**, with "Runs windowed" as its description |
| `# -windowed` | **Skipped** |
| `; -windowed` | **Skipped** |
| `# any note at all` | **Skipped** |
| blank | Skipped |

Only a `#` with whitespace in front of it starts a description, so an argument containing a hash of
its own — `-Foo=a#b` — survives intact.

So `#` and `;` mean exactly one thing: leave this line out. Comment an argument to park it in the file
without importing it, and delete the marker to bring it back. Nothing is inferred from what follows
the marker.

## Duplicates and typos

An argument already in the list is **skipped, not re-added** — the existing entry keeps its position
and its ticked state, so importing never disturbs what you already had. Matching is case-insensitive,
so `-LOG` is recognised as `-log`. Duplicates *within* the same file are caught too.

The one thing an import will change on an existing argument is a **blank** description: if the file
has one and the row doesn't, it's filled in. A description you have already written is **never**
overwritten, even when the file disagrees with it. Keeping shared wording current is a matter of
updating whatever the file is generated from, not of an import quietly rewriting everyone's notes.

When the file's wording differs from a description you already have, the dialog says so rather than
staying silent — otherwise a file with corrected text would look like it had done nothing.

An argument that doesn't start with `-` is **still imported**, but flagged. Dropping it would discard
something the file deliberately contained, while staying silent would let a typo disappear into a long
list and then quietly do nothing when the editor launches.

Everything lands in one confirmation dialog:

```
Added 3 argument(s), all inactive.

Tick the ones you want passed to the editor.

Skipped 2 that were already in the list. 1 of those gained a description from the file.
1 already had a description and kept it, so the file's wording was ignored.

1 of them doesn't start with '-' and may be typos:
windowed
```

The "all inactive" line is there because nothing appears ticked after an import, which would otherwise
look like a failure. If every argument in the file was a duplicate you get "All N argument(s) in that
file were already in the list" instead, and if nothing parsed at all, "That file didn't contain any
arguments."

**Arguments are not split on spaces.** A line reading `-game -windowed -ResX=1920` imports as one
argument, not three. Splitting on whitespace would corrupt arguments carrying quoted values, such as
`-ExecCmds="Automation RunTests Foo"`, so a line is always taken as exactly one argument.

## Round-tripping

Lines are read and written verbatim, with no escaping or quoting of any kind, so argument text
round-trips exactly however awkward it looks — `-dpcvars="Automation.GeneratePassingReports=1"` comes
back byte for byte.

There is deliberately no comma or delimiter handling. `-dpcvars=` and `-ExecCmds=` values routinely
contain commas, so any delimiter-based format would need escaping that fires constantly and makes the
file harder to read than the list it replaced. One argument per line does the whole job.

Active state is the only thing that doesn't round-trip, by design — see
[above](#active-state-is-not-carried-across).

---

# Functionality Column

The **Command Line Arguments** dialog now has two columns — **Argument** and **Functionality** — with
a visible header row and a divider you can drag.

There has never been anywhere in UGS to record what an argument actually does. A list of thirty flags
tells you nothing about which matters for the job in front of you, and that knowledge tends to live in
someone's head or a wiki page nobody opens. The Functionality column puts it next to the argument, and
because descriptions travel in the [import/export file](#import--export-of-editor-arguments), a shared
argument list documents itself.

## Editing a description

Click any cell in the Functionality column and type. **Enter** or clicking away commits, **Escape**
discards.

Descriptions are editable even on **locked default arguments**. A description is your own annotation
rather than part of the argument, so nothing about it affects what the editor receives.

The first letter is capitalised for display, so the column reads consistently however the text was
written. That's presentation only — the stored text and anything exported stay exactly as authored,
and a description starting with a symbol, digit or argument name (`-nosound disables audio`,
`3D settings`) is left alone rather than mangled. **The argument itself is never altered**; it reaches
the editor command line verbatim.

## The divider

Drag it wherever you like and the position is remembered, including across restarts. It defaults to a
60/40 split, and the two columns always add up to exactly the width of the list, so there's no dead
space to the right — including after a resize or once a scrollbar appears.

## Where settings are stored

Descriptions are saved per argument in the global UGS settings:

```
%LOCALAPPDATA%\UnrealGameSync\UnrealGameSyncV2.ini
```

Look for `EditorArgumentDescription` entries under `[General]`, in the same `(Name=..., Description=...)`
form the existing `DefaultEditorArgument` config uses. The divider position is `EditorArgumentsColumnWidth`
in the same section, where zero means "never dragged".

The existing `EditorArguments` format — `1:-log`, `0:-fastload` — is deliberately untouched, so
descriptions can't disturb arguments that were already saved.

## Implementation notes

The list is `OwnerDraw`, which suppresses the default painting of both the header row and sub-items, so
`DrawColumnHeader` and `DrawSubItem` are implemented against the active theme. Each sub-item clears its
own background: Windows frequently invalidates a single cell and raises only `DrawSubItem` for it,
without `DrawItem` for the row, so relying on the row to have cleared first leaves stale pixels until
something forces a repaint.

Making the divider draggable needed nothing beyond changing `HeaderStyle` from `None` to
`Nonclickable` — column resizing is standard ListView behaviour that a hidden header suppresses.
`Nonclickable` rather than `Clickable` because there's no sorting to offer.

In-place editing is a `TextBox` floated over the sub-item. `ListView.LabelEdit` only ever edits the
first column, so there is no native way to edit a second one.

---

# Confirm Before Closing a Workspace

Clicking a tab's close button, or middle-clicking a tab, asks before closing it. Closing a tab drops
the workspace from the open tabs, so a stray click while switching tabs is easy to make and annoying
to undo.

A tab that is busy, such as one that is syncing, skips this prompt: closing it already asks whether
to cancel the current operation, and answering **No** there keeps the tab open.

- The prompt names the tab and defaults to **No**, so pressing Enter keeps the tab open
- A closed workspace can be reopened from right-click a tab > **Recent Projects**
- On by default; turn it off with **Ask for confirmation before closing a workspace** under
  **Options > Application Settings > Tabs**

Only closes made with the mouse ask. Tabs UGS closes itself, such as replacing a tab after
**Open Project...**, removing an error panel, or closing a duplicate of an already open branch,
close without a prompt.

## Where settings are stored

```
%LOCALAPPDATA%\UnrealGameSync\UnrealGameSyncV2.ini
```

Look for `ConfirmCloseTab` under `[General]`: `1` or `0`, and absent means on.

## Implementation notes

`TabControl` raises `OnTabCloseRequested` from its mouse handler before calling `RemoveTab`, so
`RemoveTab` itself, which `MainWindow` also calls directly, never prompts. After the handler returns,
the tab is looked up again by its data rather than reused by index: the modal prompt releases mouse
capture, which clears the hovered tab index, and the tab list can change while the prompt is open.

---

# Building and Running Locally

Applies to all three features.

## Prerequisites

- Perforce client connected to the depot
- The bundled .NET 10 SDK at `Engine\Binaries\ThirdParty\DotNet\10.0\win-x64` (a system-installed
  .NET 10 SDK works too, in which case plain `dotnet build` is fine)
- A workspace synced to a recent CL

## 1. Close UGS

A running instance locks its own exe and the build will fail to copy the output. Closing the window
isn't enough — UGS minimises to the system tray rather than exiting:

```cmd
taskkill /f /im UnrealGameSync.exe
```

## 2. Build

```cmd
cd Engine\Source\Programs\UnrealGameSync

set DOTNET_ROOT=<workspace_root>\Engine\Binaries\ThirdParty\DotNet\10.0\win-x64

%DOTNET_ROOT%\dotnet.exe build UnrealGameSync\UnrealGameSync.csproj --configuration Debug
```

Expected:

```
Build succeeded.
    0 Warning(s)
    0 Error(s)
```

Output lands at:

```
Engine\Source\Programs\UnrealGameSync\UnrealGameSync\bin\Debug\net10.0-windows10.0.17763.0\UnrealGameSync.exe
```

## 3. Launch

```cmd
set DOTNET_ROOT=<workspace_root>\Engine\Binaries\ThirdParty\DotNet\10.0\win-x64

start "" "<workspace_root>\Engine\Source\Programs\UnrealGameSync\UnrealGameSync\bin\Debug\net10.0-windows10.0.17763.0\UnrealGameSync.exe"
```

UGS starts minimised to the system tray (the `^` overflow arrow at the bottom-right of the taskbar).
Click the icon to bring up the main window.

This local build shares settings and per-workspace state with your normal install, so your project
tabs carry over. Swap back to `%LOCALAPPDATA%\UnrealGameSync\Latest\UnrealGameSync.exe` when you're
done testing.

## How changes reach everyone else

You don't need to do anything for other people to get these — but it isn't instant. Normal users
launch `C:\Program Files (x86)\UnrealGameSync\UnrealGameSyncLauncher.exe`, which syncs prebuilt
binaries from Perforce rather than building from source:

```
source change in //Fortnite/Main
   -> robomerge copies into //UE6/Main and dev streams
   -> build machine builds UGS from //UE6/Main
   -> publishes binaries to //depot/InternalTools/UnrealGameSync/UnrealGameSync/bin
   -> launcher syncs that into %LOCALAPPDATA%\UnrealGameSync\Latest and runs it
```

The depot path comes from `Deployment.json`, next to the launcher in Program Files. So a feature
lands for every stream once the change has robomerged and a UGS deploy build has run.

---

# Troubleshooting

## Build and launch

**Build fails with "file is locked by UnrealGameSync"**
UGS is still running. It minimises to the tray rather than exiting — `taskkill /f /im
UnrealGameSync.exe` and rebuild.

**Build fails with "current .NET SDK does not support targeting .NET 10.0"**
You're on an older system `dotnet`. Set `DOTNET_ROOT` and call the bundled `dotnet.exe` by full path.

**UGS runs but no window appears**
Check the system tray — UGS starts minimised. If launching from a shell, make sure `DOTNET_ROOT` is
set, otherwise the exe can't find the .NET 10 runtime and exits silently.

**A feature doesn't appear at all**
You're running the deployed UGS rather than your local build. Check you launched the exe under
`bin\Debug\net10.0-windows10.0.17763.0\` and that its timestamp matches your build.

## Bisect

**"Bisect" link doesn't appear**
A sync is in progress — the link is hidden until it finishes.

**"Sync Next" isn't shown**
No candidates left between your last Pass and first Fail. Either the bisect is finished, your range
only contained two adjacent changes to begin with, or — most likely on a wide range — the part of
the range you've narrowed into hasn't been loaded yet. Click **Show more...** and it comes back.

**Fewer changes are listed than my range covers**
Expected at the start. UGS only holds the newest few hundred changes, so a range older than that
begins mostly empty. Click **Show more...** at the bottom of the list to page the rest of it in — you
don't need to cancel and restart.

**"There aren't enough changes between X and Y to bisect"**
UGS has loaded past your Start Changelist and still found fewer than two changes in the range. That
means the range really is empty — check for a mistyped changelist number, or widen it.

**Fewer candidates than expected**
A Filter is excluding changes in the range. Cancel, clear the filter, and restart the bisect.

**Bisect is still active after restarting UGS**
Intentional — progress is saved. Click **Cancel** on the status line to clear it.

## GPU driver versions

**No "Suggested GPU Driver version(s):" block appears**
`Engine/Config/BaseHardware.ini` isn't synced, or all three `[GPU_<vendor> Windows]` sections lack a
`SuggestedDriverVersion=` value. The whole block is skipped silently when no vendor data is
available, by design, so the window stays usable on workspaces that don't ship the engine config.

**Vendor row appears but no Installed sub-line**
No GPU from that vendor is present in the machine — expected on a single-vendor machine, where the
other two vendors show a suggested version and nothing else. If a card *is* present and still isn't
picked up, its `AdapterCompatibility` may not match the classifier; check
`Get-CimInstance Win32_VideoController` and report the value so the classifier can be extended.

**A GPU I removed still shows as installed**
Shouldn't happen — detection is presence-based. If it does, check the log for a
`has no matching present device` line, which indicates the stale entry was seen and correctly
skipped.

**NVIDIA/Intel Installed version shows a long number instead of marketing format**
The driver version didn't match the expected `XX.0.NN.NNNN` shape, so the formatter fell back to the
raw string. Capture the raw `DriverVersion` so the converter can be adjusted.

**AMD Installed bold is neutral (no green/red)**
Either the driver date is missing/unparseable, or `[GPU_AMD Windows]` has no
`+DriverDenyList=(DriverDate="<…", …)` entries. With no threshold to compare against, the feature
deliberately shows no verdict rather than guess.

**Install badge opens nothing / opens the wrong page**
The badge calls `explorer.exe <url>`. If your default browser or URL-protocol associations are
broken, fix that first.

**Different tabs show identical values when you expected them to differ**
The two workspaces genuinely have the same `SuggestedDriverVersion`. Open each `BaseHardware.ini` to
confirm — the feature reads per-tab, with no cross-workspace caching.

## Custom tab labels

**"Custom..." menu item doesn't appear**
You're running the old UGS exe. Verify the build output timestamp and that you launched the path
under `bin\Debug\net10.0-windows10.0.17763.0\`.

**Tab colour doesn't update after picking one**
The tint only applies while the **Custom** label type is active. Switching to another label type
reverts tabs to default; your values are kept and restored when you switch back.

**A saved colour isn't restored**
Check `CustomTabColor` in `<workspace_root>\.ugs\settings.json` is a six-digit `RRGGBB` string.
Malformed values are ignored and fall back to the default tint rather than erroring.

## Log panel height

**The log panel opens at an odd height on a tab I've never adjusted**
Expected. With no saved height the splitter starts at its designer-supplied position. Drag it once and
that tab will remember it.

**The height changes by itself between sessions**
Shouldn't happen. If it does, check `FixedPanel` is still `Panel2` on `LogSplitContainer` — with the
`SplitContainer` default of `None`, resizing rescales the panels and overwrites the restored height.

**Height isn't remembered**
Confirm `LogWindowHeight` is present and non-zero in that workspace's
`<workspace_root>\.ugs\settings.json`. It's written when you release the splitter, so check the file
after a drag rather than after a restart. Note each tab has its own file — adjusting one workspace
never affects another.

**Two tabs show different log heights**
Intended: the height is per workspace. Only visibility (`ShowLogWindow`) is global.

**The restored height is smaller than what I set**
It's clamped to the space available between `Panel1MinSize` and `Panel2MinSize`. Restoring into a
window shorter than the one it was saved from will shrink it to fit.

## Import / export of editor arguments

**A whole command line imported as a single argument**
Expected — lines aren't split on spaces, because that would corrupt arguments with quoted values. Put
one argument per line.

**Nothing was added and I got "That file didn't contain any arguments"**
Every line was blank or commented out. Note that `#` and `;` skip a line unconditionally, so a file
where everything is commented imports nothing by design.

**Nothing is ticked after importing**
Intended. Every imported argument arrives inactive so the file can't dictate what runs; tick what you
need for the stream and test you're on.

**An argument in the file wasn't imported**
It's commented out. Delete the leading `#` or `;` to include it.

**Fewer arguments than the file contains**
Duplicates are skipped, case-insensitively, both against the existing list and within the file. The
dialog reports the skipped count.

**"…may be typos" warning on import**
Those lines don't start with `-`. They were still imported — delete or fix them in the list. Usually a
dropped dash, occasionally a stray line of prose in a hand-written file.

## Functionality column

**A description shows capitalised but the file has it lower case**
Working as intended — the capital is applied for display only, so the file and the stored text keep
whatever you wrote. Click the cell to edit and you'll see the raw text.

**A description didn't capitalise**
It doesn't start with a lower-case letter. Descriptions opening with a symbol, digit or an argument
name are left alone deliberately, since forcing a capital there does more harm than good.

**Typing in a Functionality cell does nothing**
Click directly in the Functionality column rather than on the argument. Clicking the first column
starts editing the argument instead, and that's blocked on locked default arguments.

**A description disappeared after editing**
Escape discards an edit in progress, and so does closing the dialog with Cancel. Commit with Enter or
by clicking away, then Ok.

**An import didn't update a description I expected it to**
By design — a description already written is never overwritten, only a blank one is filled in. The
import dialog reports how many kept their existing text. Clear the cell first if you want the file's
version, or fix it at the source the file comes from.

**Dead space to the right of the Functionality column**
Shouldn't happen — the columns are sized from the list's client width and always fill it. If you see
it, note what you did to the window or divider first, since that's a repaint or sizing bug worth
fixing rather than a setting.
