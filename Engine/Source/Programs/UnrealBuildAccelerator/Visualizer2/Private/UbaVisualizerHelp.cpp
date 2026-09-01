// Copyright Epic Games, Inc. All Rights Reserved.
#include "UbaVisualizer.h"
#include "UbaVersion.h"
#include "UbaNetworkBackendTcp.h"

namespace uba
{
	void Visualizer::ShowHelp()
	{
		Unselect();
		m_helpVisible = true;
		m_selectionPinned = true;
		m_tooltipScroll = 0;
		m_tooltipScrollRemainder = 0;
		auto button = GetSummaryButtonRect(Button_Help);
		m_tooltipAnchor = {button.right, button.bottom - 12};
		Redraw(false);
	}

	void Visualizer::BuildHelpTooltip(TooltipReport& report, bool mac)
	{
		report = {};
		report.wrapAtWords = true;
		report.maxWidth = 680;
		auto section = [&](StringView title) { report.Add(TooltipReport::Section, title); };
		auto tip = [&](StringView gesture, StringView action) { report.Add(TooltipReport::Pair, gesture, action); };
		report.Add(TooltipReport::Title, TCV("UbaVisualizer2 · Help"));
		tip(TCV("Version"), ToView(GetVersionString()));
		StringBuffer<> value;
		tip(TCV("Trace formats"), value.Appendf(TC("v%u – v%u"), TraceReadCompatibilityVersion, TraceVersion));
		report.Add(TooltipReport::Note, TCV("Scroll this card to see more. Press Esc or click outside to close. The build keeps running."));
		section(TCV("Navigate and zoom"));
		tip(TCV("Scroll"), mac ? TCV("Move vertically; two-finger trackpad scrolling also moves horizontally.") : TCV("Move vertically through sessions and process lanes."));
		tip(TCV("Drag empty canvas"), TCV("Pan the view. Middle-button dragging also pans."));
		tip(TCV("Ctrl + scroll on titles"), TCV("Resize title, summary and timeline text. Process text has its own size."));
		tip(TCV("Ctrl + scroll on graphs"), TCV("Change graph height without changing process lanes. Graphs and processes share the same time axis."));
		tip(TCV("Ctrl + scroll on processes"), TCV("Change process lane height. Labels appear when there is enough room; Show text in process bars can hide them."));
		tip(TCV("Shift + scroll"), TCV("Zoom time horizontally around the pointer. Manual time zoom turns off automatic horizontal fitting; restore it in Options."));
		if (mac)
		{
			tip(TCV("Cmd + scroll"), TCV("Also zooms time horizontally."));
			tip(TCV("Pinch on trackpad"), TCV("Resize the section under the pointer, like Ctrl + scroll."));
		}
		section(TCV("Views, layers and helpers"));
		tip(TCV("Layers / Ctrl+L"), TCV("Show or hide graphs, process bars, status, worker threads and other overview layers. Graph-height presets are here too."));
		tip(TCV("Ctrl+Tab"), TCV("Switch between Overview and Active Work. Options also has the view switch; Overview returns from Active Work."));
		tip(TCV("Active Work"), TCV("Only unfinished processes are shown. Rows expand as work finishes and text fades in. Ctrl + scroll adjusts their maximum height."));
		tip(TCV("Click a session title"), TCV("Expand or collapse that session. Info shows details; the adjacent link opens the helper's client page when available."));
		tip(TCV("Expand / collapse all"), TCV("Use Layers to affect all helpers, not the main session. Options can collapse disconnected helpers or start new helpers collapsed."));
		section(TCV("Inspect, select and copy"));
		tip(TCV("Hover"), TCV("Inspect a process, graph sample, Info button or error count. Click the same target to pin its details."));
		tip(TCV("Pinned details"), TCV("The accent outline and Pinned label confirm it is locked. Scrolling stays inside the card, including Ctrl + scroll."));
		tip(TCV("Drag text / Shift-click"), TCV("Select text or extend the selection. Right-click for copy commands."));
		tip(mac ? TCV("Cmd+C / Cmd+A") : TCV("Ctrl+C / Ctrl+A"), TCV("Copy selected text / select all details. Copy all details in the menu includes offscreen rows."));
		tip(TCV("File paths in errors"), TCV("Hover to underline a path; click to open it, or right-click to copy its path. Missing local files can still be copied."));
		tip(TCV("First error"), TCV("Errors can open automatically on the first failure. Toggle Automatically show first error in Options."));
		section(TCV("Find and replay"));
		tip(TCV("Type in Overview"), TCV("Filter process descriptions and breadcrumbs, or work entries. Backspace edits the filter; Esc clears it. Close pinned details first."));
		tip(TCV("Click the bottom timeline"), TCV("Seek within a recorded or locally readable trace. Network streams cannot seek."));
		tip(TCV("Space"), TCV("Pause or resume playback. For a completed trace, use Replay in Options to start again."));
		tip(mac ? TCV("+ / -") : TCV("Keypad + / -"), TCV("Increase or decrease replay speed. Options also offers Replay and Jump to end."));
		tip(TCV("Help / F1"), TCV("Open this card again. Theme, text, auto-fit and other preferences are in Options."));
		section(TCV("Command line"));
		if (mac)
		{
			tip(TCV("UbaVisualizer2 \"trace.uba\""), TCV("Open a recording; pass the file path as the first argument. Quote paths containing spaces."));
			tip(TCV("No arguments"), TCV("Listen for live sessions on the Default channel."));
			report.Add(TooltipReport::Note, TCV("The macOS launcher currently accepts a positional trace path, not the Windows switches. Use Options for replay; settings are in ~/.epic/UbaVisualizer2Config.toml."));
		}
		else
		{
			report.Add(TooltipReport::Note, TCV("Use -name=value syntax. Quote file paths containing spaces. With no source specified, listen on the Default channel."));
			tip(TCV("trace.uba / -file=<path>"), TCV("Open a recorded trace. A positional file path is also accepted."));
			tip(TCV("-replay[=<speed>]"), TCV("Replay incrementally; the optional integer speed defaults to 1."));
			tip(TCV("-listen[=<channel>]"), TCV("Listen for session announcements; the channel defaults to Default."));
			tip(TCV("-host=<host>[:<port>]"), value.Clear().Appendf(TC("Connect to a remote UBA host; the default port is %u."), DefaultPort));
			tip(TCV("-port=<port>"), TCV("Set the remote connection port separately."));
			tip(TCV("-named=<name>"), TCV("Attach to a named trace memory buffer."));
			tip(TCV("-config=<path>"), TCV("Use a specific configuration file."));
			tip(TCV("-parent=<hwnd>"), TCV("Embed in a Windows parent window, using its host-supplied handle. Active Work is the default embedded view."));
			tip(TCV("-nocopy"), TCV("Run this executable directly instead of copying it to the temporary directory first."));
			tip(TCV("-d2d / -gdi"), TCV("Choose Direct2D or the GDI fallback renderer."));
			tip(TCV("-ownerPid / -ownerId"), TCV("Integration arguments, supplied as -ownerPid=<pid> and -ownerId=<id>, for identifying the owning build process."));
			tip(TCV("-help"), TCV("Show command-line usage and exit."));
			report.Add(TooltipReport::Text, TCV("Example: UbaVisualizer2.exe -file=\"C:\\Traces\\Build.uba\" -replay=2 -nocopy"));
		}
	}

	void Visualizer::PaintHelpTooltip(PaintContext& context)
	{
		if (m_helpReport.rows.empty()) BuildHelpTooltip(m_helpReport, !PLATFORM_WINDOWS);
		PaintTooltipReport(context, m_helpReport);
	}
}
