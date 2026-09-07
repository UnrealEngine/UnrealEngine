// Copyright Epic Games, Inc. All Rights Reserved.
#include "UbaVisualizer.h"

namespace uba
{
	bool Visualizer::AutoShowFirstError()
	{
		// The scheduler's aggregate count can arrive one update before process
		// details. Defer auto-popup until there is something real to show; this also
		// prevents Ctrl-C cleanup errors from flashing an empty card before their
		// cancellation exits have been parsed and filtered.
		if (!m_traceView.finished && m_traceView.failedProcesses.empty() && GetVisibleErrorCount()) return false;
		if (!GetVisibleErrorCount())
		{
			bool dismissed = m_errorsSelected;
			if (dismissed) { m_selectionPinned = false; Unselect(); }
			if (m_traceView.processCancellationObserved) m_firstErrorObserved = false;
			return dismissed;
		}
		if (m_firstErrorObserved) return false;
		m_firstErrorObserved = true;
		if (!m_config.AutoShowFirstError) return false;
		Unselect();
		m_errorsSelected = true;
		m_selectionPinned = true;
		m_tooltipScroll = 0;
		m_tooltipActionStatus.clear();
		// Loading a completed trace can precede the first header paint. Never depend
		// on the mouse position or a previous trace's hit rectangle in that case.
		m_tooltipAnchor = m_errorCountRect.right > m_errorCountRect.left
			? POINT{m_errorCountRect.left, m_errorCountRect.bottom}
			: POINT{8, m_defaultFont.height + 4};
		return true;
	}

	void TooltipReport::AddDiagnosticText(const TString& log)
	{
		auto& report = *this;
		StringBuffer<> text;
		auto addRow = [&](TooltipReport::Kind kind, StringView value, bool continuation)
		{
			report.Add(kind, value);
			report.rows.back().copyContinuation = continuation;
		};
		auto addDiagnostic = [&](StringView line, bool continuation = false)
		{
			// UbaObjTool and other tools append an absolute filename in parentheses.
			// Give it its own quieter row, leaving the error itself easy to scan.
			// Link detection never probes the local filesystem; the path can be remote.
			if (line.count && line.data[line.count - 1] == ')')
				for (u32 i = 1; i + 4 < line.count; ++i)
				{
					if (line.data[i - 1] != ' ' || line.data[i] != '(') continue;
					tchar drive = line.data[i + 1];
					bool drivePath = ((drive >= 'a' && drive <= 'z') || (drive >= 'A' && drive <= 'Z')) && line.data[i + 2] == ':' && (line.data[i + 3] == '\\' || line.data[i + 3] == '/');
					if (!drivePath && line.data[i + 1] != '/') continue;
					StringView path(line.data + i + 1, line.count - i - 2);
					addRow(TooltipReport::Text, StringView(line.data, i), continuation);
					addRow(IsSourceFilePath(path) ? TooltipReport::SourceLink : TooltipReport::Note, StringView(line.data + i, line.count - i), true);
					if (report.rows.back().kind == TooltipReport::SourceLink) report.rows.back().source.path.assign(path.data, path.count);
					return;
				}
			// Also recognize a standalone path without a compiler line/column suffix.
			StringView path = line;
			if (path.count > 1 && path.data[0] == '"' && path.data[path.count - 1] == '"') path = StringView(path.data + 1, path.count - 2);
			if (!IsSourceFilePath(path))
			{
				u32 position = 0, begin = 0, length = 0;
				bool continues = continuation;
				while (FindDiagnosticPath(line, position, begin, length))
				{
					if (begin > position) { addRow(TooltipReport::Text, StringView(line.data + position, begin - position), continues); continues = true; }
					StringView target(line.data + begin, length);
					addRow(TooltipReport::SourceLink, target, continues);
					report.rows.back().source.path.assign(target.data, target.count);
					continues = true;
					position = begin + length;
				}
				if (position)
				{
					if (position < line.count) addRow(TooltipReport::Text, StringView(line.data + position, line.count - position), true);
					return;
				}
			}
			addRow(IsSourceFilePath(path) ? TooltipReport::SourceLink : TooltipReport::Text, line, continuation);
			if (report.rows.back().kind == TooltipReport::SourceLink) report.rows.back().source.path.assign(path.data, path.count);
		};
		// A log entry can contain several lines. Keep notes, source excerpts and
		// caret lines as context; compiler errors aren't always tagged Error.
		for (size_t begin = 0; begin < log.size();)
		{
			size_t end = begin;
			while (end < log.size() && log[end] != '\n' && log[end] != '\r') ++end;
			StringView line(log.data() + begin, u32(end - begin));
			SourceLocation source; u32 message = 0; bool includedFrom = false;
			if (ParseDiagnosticSource(line, source, message, &includedFrom))
			{
				text.Clear().Append(source.path).Appendf(TC(":%u"), source.line);
				if (source.column) text.Appendf(TC(":%u"), source.column);
				// Preserve include-stack context and punctuation in the displayed
				// (and copied) line; only the parsed filename goes to the opener.
				report.Add(TooltipReport::SourceLink, includedFrom ? StringView(line.data, message) : StringView(text));
				report.rows.back().source = std::move(source);
				if (message < line.count) addDiagnostic(StringView(line.data + message, line.count - message), true);
			}
			else if (line.count) addDiagnostic(line);
			else report.Add(TooltipReport::Spacer, {});
			begin = end;
			if (begin < log.size() && log[begin++] == '\r' && begin < log.size() && log[begin] == '\n') ++begin;
		}
	}

	void Visualizer::BuildErrorTooltip(TooltipReport& report)
	{
		report = {}; report.interactive = true; report.diagnosticLayout = true;
		StringBuffer<> text;
		u32 count = GetVisibleErrorCount();
		report.Add(TooltipReport::Title, text.Appendf(TC("%u %s"), count, count == 1 ? TC("error") : TC("errors")));
		if (m_traceView.failedProcesses.empty())
		{
			report.Add(TooltipReport::Text, TCV("The trace reports errors but contains no matching failed-process details yet."));
			return;
		}
		if (m_traceView.failedProcesses.size() != count)
			report.Add(TooltipReport::Note, text.Clear().Appendf(TC("%u recorded failed attempts. Retries or missing records can differ from the build error count."), u32(m_traceView.failedProcesses.size())));
		for (auto& location : m_traceView.failedProcesses)
		{
			auto& process = m_traceView.GetProcess(location);
			auto& group = report.errorGroups.emplace_back();
			group.firstRow = u32(report.rows.size());
			report.Add(TooltipReport::Section, process.description);
			report.rows.back().copyBlankLineBefore = report.errorGroups.size() > 1;
			// Traces store the exit status as u32; display negative 32-bit codes as
			// signed values (in particular, 0xffffffff is -1), without changing the trace.
			report.Add(TooltipReport::Note, text.Clear().Appendf(TC("%s \u00B7 process %u \u00B7 exit %d"), m_traceView.GetSession(location).name.c_str(), process.id, int(process.exitCode)));
			if (process.logLines.empty()) report.Add(TooltipReport::Text, TCV("No diagnostic output was recorded for this process."));
			for (auto& entry : process.logLines) report.AddDiagnosticText(entry.text);
			group.endRow = u32(report.rows.size());
		}
	}

	void Visualizer::PaintErrorTooltip(PaintContext& context)
	{
		u32 errorCount = GetVisibleErrorCount();
		if (m_errorReport.rows.empty() || (!IsTooltipSelectionHeld(m_errorReport) && (m_errorReportCount != errorCount || m_errorReportFailures != m_traceView.failedProcesses.size())))
		{
			BuildErrorTooltip(m_errorReport);
			m_errorReportCount = errorCount; m_errorReportFailures = m_traceView.failedProcesses.size();
		}
		PaintTooltipReport(context, m_errorReport);
	}
}
