// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using OpenTelemetry.Trace;

namespace UnrealBuildTool;

/// <summary>
/// Scope that restores the span that new spans are parented to when it is disposed.
///
/// <see cref="Tracer.StartActiveSpan(String, SpanKind, in SpanContext, SpanAttributes, IEnumerable{Link}, DateTimeOffset)"/>
/// makes the span it creates the current one and only restores the previous span when that span is
/// ended, which is not enough for a span that outlives the scope it was created in. Work that is spread
/// over several parallel phases needs both halves of this scope:
///
/// * A callback that starts a span it does not end has to restore the current span before it returns,
///   otherwise the span leaks into whatever the thread runs next. Parallel2 runs many callbacks in
///   sequence on each of its threads, and runs some of them on the thread that started the loop.
/// * A callback that continues work for a span started elsewhere has to make that span current again,
///   without ending it, so the spans it starts are parented to it.
/// </summary>
internal readonly struct CurrentSpanScope : IDisposable
{
	/// <summary>
	/// Remembers the current span so it can be restored when the scope is disposed
	/// </summary>
	public static CurrentSpanScope SaveCurrent()
	{
		return new CurrentSpanScope(null);
	}

	/// <summary>
	/// Makes an already started span the current one without taking over its lifetime. Spans started
	/// while the scope is alive are parented to it, but disposing the scope does not end it.
	/// </summary>
	/// <param name="span">The span to make current. Null leaves the current span as it is</param>
	public static CurrentSpanScope MakeCurrent(TelemetrySpan? span)
	{
		return new CurrentSpanScope(span);
	}

	private CurrentSpanScope(TelemetrySpan? spanToMakeCurrent)
	{
		_previousSpan = Activity.Current;

		// Context is invalid for the no-op span returned when nothing is listening for spans
		if (spanToMakeCurrent != null && spanToMakeCurrent.Context.IsValid)
		{
			Tracer.WithSpan(spanToMakeCurrent);
		}
	}

	/// <summary>
	/// Restores the span that was current when the scope was created
	/// </summary>
	public void Dispose()
	{
		Activity.Current = _previousSpan;
	}

	private readonly Activity? _previousSpan;
}
