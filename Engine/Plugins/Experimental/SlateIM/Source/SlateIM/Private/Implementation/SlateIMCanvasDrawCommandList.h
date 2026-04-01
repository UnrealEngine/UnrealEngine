// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "Containers/Array.h"
#include "Delegates/DelegateCombinations.h"

#include "SlateIMCanvasDrawCommandList.generated.h"

class UCanvas;

namespace SlateIM::Canvas
{
	enum class ECanvasUpdateType : uint8;
}

UCLASS()
class USlateIMCanvasDrawCommandList : public UObject
{
	GENERATED_BODY()

public:
	DECLARE_DELEGATE_OneParam(FCanvasDrawCommand, UCanvas*)

	USlateIMCanvasDrawCommandList();

	SlateIM::Canvas::ECanvasUpdateType GetUpdateType() const;

	void SetUpdateType(SlateIM::Canvas::ECanvasUpdateType InUpdateType);

	void Invalidate();

	bool NeedsUpdate() const;

	void EnqueueCommand(FCanvasDrawCommand&& InDrawCommand);

	UFUNCTION()
	void ProcessCommands(UCanvas* InCanvas, int32 InWidth, int32 InHeight);

protected:
	SlateIM::Canvas::ECanvasUpdateType UpdateType;
	bool bInvalidated = false;
	TArray<FCanvasDrawCommand> DrawCommands;
};
