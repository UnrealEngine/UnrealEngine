// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasDropPaths.h"

#include "Dom/JsonValue.h"
#include "HAL/PlatformTime.h"
#include "Input/DragAndDrop.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

namespace UnrealCanvasDropPathDefs
{
	/** A drag enters, then drops; the page asks right after its drop event.
	 *  Paths older than this belong to a drag that never dropped here. */
	constexpr double MaxAgeSeconds = 120.0;
}

FString UUnrealCanvasDropBinding::TakeDroppedFiles()
{
	TArray<TSharedPtr<FJsonValue>> Values;
	if (FPlatformTime::Seconds() - CapturedAt <= UnrealCanvasDropPathDefs::MaxAgeSeconds)
	{
		for (const FString& File : Files)
		{
			Values.Add(MakeShared<FJsonValueString>(File));
		}
	}
	Files.Reset();

	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Values, Writer);
	return Out;
}

void UUnrealCanvasDropBinding::SetDraggedFiles(const TArray<FString>& InFiles)
{
	Files = InFiles;
	CapturedAt = FPlatformTime::Seconds();
}

void SUnrealCanvasDropPathTap::Construct(const FArguments& InArgs)
{
	Binding = InArgs._Binding;
	ChildSlot
	[
		InArgs._Content.Widget
	];
}

void SUnrealCanvasDropPathTap::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	// Every drag that enters replaces the list, so the paths of a file drag that
	// was cancelled do not outlive it. There is no reliable leave to clear on:
	// Slate can send drag-leave after the drop, before the page asks. What is
	// left, a stale list read by a later file drop, cannot misfire either, since
	// the page only takes a path whose file name matches a file it received.
	const TSharedPtr<FExternalDragOperation> External = DragDropEvent.GetOperationAs<FExternalDragOperation>();
	if (UUnrealCanvasDropBinding* B = Binding.Get())
	{
		B->SetDraggedFiles(External.IsValid() && External->HasFiles() ? External->GetFiles() : TArray<FString>());
	}
	SCompoundWidget::OnDragEnter(MyGeometry, DragDropEvent);
}
