// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "DoodleEditorToolboxContext.generated.h"

#define UE_API DOODLEEDITOR_API

class FUICommandList;

namespace UE::Doodle
{

class FEditorToolbox;
class SEditorCanvas;
class SSlateCanvas;
struct FDoodleScene;

UCLASS(MinimalAPI)
class UDoodleEditorToolboxContext : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(TSharedRef<const FEditorToolbox> InToolbox, TSharedRef<FUICommandList> InCommandList);

	/** Returns the toolbox for this context */
	TSharedPtr<const FEditorToolbox> GetToolbox() const;

	/** Finds the context of the toolbox's canvas */
	UE_API UObject* FindCanvasContext(UClass* InContextClass) const;

	template<typename T> requires std::is_base_of_v<UObject, T>
	T* FindCanvasContext() const
	{
		return (T*)FindCanvasContext(T::StaticClass());
	}

	/** Returns the canvas widget associated with the toolbox (does not include the toolbox itself) */
	UE_API TSharedPtr<SSlateCanvas> GetDrawCanvas() const;

	/** Gets the command list for this context. Internal use only. */
	TSharedPtr<FUICommandList> GetCommandList() const;

private:
	TSharedPtr<SEditorCanvas> GetEditorCanvas() const;

	/** Toolbox that created this context */
	TWeakPtr<const FEditorToolbox> ToolboxWeak;

	/** Command list for this context */
	TSharedPtr<FUICommandList> CommandList;
};

} // UE::Doodle

#undef UE_API
