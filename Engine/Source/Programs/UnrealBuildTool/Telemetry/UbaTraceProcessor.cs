// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using EpicGames.UBA;
using OpenTelemetry;
using OpenTelemetry.Trace;

namespace UnrealBuildTool;

internal class UbaTraceProcessor(ITrace ubaTrace) : BaseProcessor<Activity>
{
	public const string HideFromUbaAttribute = "hide_from_uba";

	public static SpanAttributes HideFromUba => new([new KeyValuePair<string, object?>(HideFromUbaAttribute, true)]);

	public override void OnStart(Activity data)
	{
		base.OnStart(data);

		if (data.GetTagItem(HideFromUbaAttribute) is not null)
		{
			return;
		}
		data.AddTag(TagName, _ubaTrace.TaskBegin(data.OperationName, ""));
	}

	public override void OnEnd(Activity data)
	{
		base.OnEnd(data);
		uint? maybeUbaTaskId = data.GetTagItem(TagName) as uint?;
		if (maybeUbaTaskId is { } ubaTaskId)
		{
			_ubaTrace.TaskEnd(ubaTaskId);
		}
	}

	protected override void Dispose(bool disposing)
	{
		base.Dispose(disposing);
		_ubaTrace.Dispose();
	}

	private readonly ITrace _ubaTrace = ubaTrace;
	private const string TagName = "uba_task_id";
}