// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ToolsetRegistry/ToolCallContext.h"

#include "ToolCallContextPrivate.h"

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "UObject/UObjectAnnotation.h"

namespace UE::ToolsetRegistry::Private
{
	struct FToolCallAttributionAnnotation
	{
		TOptional<FCallAttribution> Attribution;

		bool IsDefault() const { return !Attribution.IsSet(); }
	};

	static FUObjectAnnotationSparse<FToolCallAttributionAnnotation, true> ToolCallAttributions;

	void InstallToolCallContext(UAsyncFunctionResult& Result, TOptional<FToolCallContext> Context)
	{
		check(IsInGameThread());
		if (!Context.IsSet())
		{
			return;
		}

		if (Context->Attribution.IsSet() && !Result.GetToolCallContext())
		{
			// Attribution must be available when the result publishes the base context.
			ToolCallAttributions.AddAnnotation(&Result, FToolCallAttributionAnnotation{MoveTemp(Context->Attribution)});
		}
		Result.SetToolCallContext(UE::AsyncFunctionResult::FAsyncFunctionResultContext{MoveTemp(Context->ToolCallId), MoveTemp(Context->CancellationToken), Context->CaptureBuffer});
	}

	TOptional<FToolCallContext> CopyToolCallContext(const UAsyncFunctionResult* Result)
	{
		if (const UE::AsyncFunctionResult::FAsyncFunctionResultContext* Context = Result ? Result->GetToolCallContext() : nullptr)
		{
			return FToolCallContext{Context->ToolCallId, Context->CancellationToken, Context->CaptureBuffer, ToolCallAttributions.GetAnnotation(Result).Attribution};
		}
		return {};
	}
}
