// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasDropPaths.h"

#include "AssetImportTask.h"
#include "AssetSelection.h"
#include "AssetToolsModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "IAssetTools.h"
#include "Input/DragAndDrop.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "SWebBrowser.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Styling/AppStyle.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealCanvasBridgeModule.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace UnrealCanvasDropPathDefs
{
	/** A drag enters, then drops; the page asks right after its drop event.
	 *  Paths older than this belong to a drag that never dropped here. */
	constexpr double MaxAgeSeconds = 120.0;

	/** Window CustomEvents the page listens for (src/lib/unreal/assetDrop.ts, src/lib/unreal/dragOut.ts). */
	constexpr const TCHAR* AssetDropEvent = TEXT("ue:asset-drop");
	constexpr const TCHAR* DragOutEndEvent = TEXT("ue:drag-out-end");

	/** The drag-out label sits below and right of the cursor, clear of what the cursor points at. */
	const FVector2D DecoratorOffset(16.0, 16.0);

	FString ToJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
		return Out;
	}
}

void UUnrealCanvasDropBinding::BeginDestroy()
{
	if (DragOutTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DragOutTicker);
		DragOutTicker.Reset();
	}
	if (GEditor)
	{
		if (UEditorAssetSubsystem* EditorAssets = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>())
		{
			EditorAssets->GetOnExtractAssetFromFile().Remove(ExtractAssetHandle);
		}
		GEditor->OnLevelActorAdded().Remove(ActorAddedHandle);
	}
	if (DragOutDecorator.IsValid() && FSlateApplication::IsInitialized())
	{
		DragOutDecorator->RequestDestroyWindow();
	}
	DragOutDecorator.Reset();
	Super::BeginDestroy();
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

bool UUnrealCanvasDropBinding::BeginDragOut(const FString& Request)
{
	if (!FSlateApplication::IsInitialized() || DragOutTicker.IsValid())
	{
		UE_LOGF(LogUnrealCanvasBridge, Log, "BeginDragOut: refused, a drag out is already in progress.");
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<SUnrealCanvasDropPathTap> PanelWidget = Panel.Pin();
	if (!PanelWidget.IsValid() || Slate.IsDragDropping() || !Slate.GetPressedMouseButtons().Contains(EKeys::LeftMouseButton))
	{
		UE_LOGF(LogUnrealCanvasBridge, Log, "BeginDragOut: refused (panel %ls, another drag %ls, left button %ls).",
			PanelWidget.IsValid() ? TEXT("shown") : TEXT("gone"),
			Slate.IsDragDropping() ? TEXT("in progress") : TEXT("none"),
			Slate.GetPressedMouseButtons().Contains(EKeys::LeftMouseButton) ? TEXT("down") : TEXT("up"));
		return false;
	}

	TSharedPtr<FJsonObject> Parsed;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Request), Parsed) || !Parsed.IsValid())
	{
		UE_LOGF(LogUnrealCanvasBridge, Warning, "BeginDragOut: the request is not a JSON object.");
		return false;
	}
	TArray<FString> RequestFiles;
	FString Folder;
	FString Label;
	Parsed->TryGetStringArrayField(TEXT("files"), RequestFiles);
	Parsed->TryGetStringField(TEXT("folder"), Folder);
	Parsed->TryGetStringField(TEXT("label"), Label);
	if (RequestFiles.IsEmpty() || !FPackageName::IsValidLongPackageName(Folder))
	{
		UE_LOGF(LogUnrealCanvasBridge, Warning, "BeginDragOut: the request needs files and a content folder (folder '%ls').", *Folder);
		return false;
	}
	for (const FString& File : RequestFiles)
	{
		if (FPaths::IsRelative(File) || !IFileManager::Get().FileExists(*File))
		{
			UE_LOGF(LogUnrealCanvasBridge, Warning, "BeginDragOut: no file at '%ls'.", *File);
			return false;
		}
	}

	FWidgetPath FoundPath;
	if (!Slate.FindPathToWidget(PanelWidget.ToSharedRef(), FoundPath))
	{
		UE_LOGF(LogUnrealCanvasBridge, Log, "BeginDragOut: refused, the panel is not on screen.");
		return false;
	}
	// Starting a drag routes events along this path, which reads a pointer position per widget, and a found path
	// holds none: one is made of the same widgets with an empty position each, as a hit test makes.
	TArray<FWidgetAndPointer> PanelWidgets;
	for (int32 Index = 0; Index < FoundPath.Widgets.Num(); ++Index)
	{
		PanelWidgets.Emplace(FoundPath.Widgets[Index]);
	}
	const FWidgetPath PanelPath(PanelWidgets);
	const FVector2D Cursor = Slate.GetCursorPos();
	FWidgetPath UnderCursor = Slate.LocateWindowUnderMouse(Cursor, Slate.GetInteractiveTopLevelWindows());
	if (!UnderCursor.IsValid())
	{
		// Over no editor window: the drag starts from the panel and enters whatever the cursor reaches next.
		UnderCursor = PanelPath;
	}

	const TSharedRef<FExternalDragOperation> Operation = FExternalDragOperation::NewFiles(RequestFiles);
	const int32 UserIndex = Slate.GetUserIndexForMouse();
	const FPointerEvent Pointer(
		FSlateApplication::CursorPointerIndex,
		Cursor,
		Slate.GetLastCursorPos(),
		Slate.GetPressedMouseButtons(),
		EKeys::Invalid,
		0.0f,
		Slate.GetModifierKeys());
	Slate.ProcessReply(PanelPath, FReply::Handled().BeginDragDrop(Operation), &UnderCursor, &Pointer, UserIndex);
	if (Slate.GetDragDroppingContent().Get() != &Operation.Get())
	{
		UE_LOGF(LogUnrealCanvasBridge, Log, "BeginDragOut: Slate did not start the drag.");
		return false;
	}

	DragOut = Operation;
	DragOutFiles = MoveTemp(RequestFiles);
	DragOutFolder = MoveTemp(Folder);
	DragOutAssets.Reset();
	DragOutImported.Reset();
	DragOutUnplaceable.Reset();
	bDragOutImportTried = false;
	bDragOutPlacedActor = false;

	if (GEditor)
	{
		if (UEditorAssetSubsystem* EditorAssets = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>())
		{
			ExtractAssetHandle = EditorAssets->GetOnExtractAssetFromFile().AddUObject(this, &UUnrealCanvasDropBinding::ExtractAssetsFromFiles);
		}
		ActorAddedHandle = GEditor->OnLevelActorAdded().AddUObject(this, &UUnrealCanvasDropBinding::HandleLevelActorAdded);
	}

	// A drag of files draws nothing at the cursor. Without a label the drag looks like nothing is held.
	if (!Label.IsEmpty())
	{
		DragOutDecorator = SWindow::MakeCursorDecorator();
		DragOutDecorator->SetContent(
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Menu.Background"))
			.Padding(FMargin(8.0f, 4.0f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(Label))
			]);
		Slate.AddWindow(DragOutDecorator.ToSharedRef(), /*bShowImmediately*/ true);
		DragOutDecorator->MoveWindowTo(Cursor + UnrealCanvasDropPathDefs::DecoratorOffset);
	}

	DragOutTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UUnrealCanvasDropBinding::TickDragOut));
	return true;
}

void UUnrealCanvasDropBinding::ExtractAssetsFromFiles(const TArray<FString>& InFiles, TArray<FAssetData>& OutAssets)
{
	// Another listener made something of the files already (Media Plate's, for a video): the viewport places that.
	if (!OutAssets.IsEmpty() || !DragOut.IsValid() || InFiles != DragOutFiles)
	{
		return;
	}

	// The viewport asks on every drag-over, and places only what it was given while the cursor moved over it, so the
	// first ask imports and every later one gets the same assets.
	if (!bDragOutImportTried)
	{
		bDragOutImportTried = true;

		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		TArray<TStrongObjectPtr<UAssetImportTask>> Tasks;
		TArray<UAssetImportTask*> TaskList;
		for (const FString& File : DragOutFiles)
		{
			FString PackageName;
			FString AssetName;
			AssetTools.CreateUniqueAssetName(DragOutFolder / FPaths::GetBaseFilename(File), FString(), PackageName, AssetName);

			UAssetImportTask* Task = NewObject<UAssetImportTask>();
			Task->Filename = File;
			Task->DestinationPath = DragOutFolder;
			Task->DestinationName = AssetName;
			Task->bAutomated = true;
			Task->bSave = false;
			Task->bAsync = false;
			TaskList.Add(Task);
			Tasks.Emplace(Task);
		}
		AssetTools.ImportAssetTasks(TaskList);

		for (const TStrongObjectPtr<UAssetImportTask>& Task : Tasks)
		{
			// The level is given what an actor factory places (a mesh, a splat); the materials and textures an import
			// makes beside it come along. An import with nothing placeable (a picture) is not given, and goes at the
			// end: another listener may place the file its own way (Media Plate's, for a picture or a video).
			UObject* Placeable = nullptr;
			for (UObject* Object : Task->GetObjects())
			{
				if (Object != nullptr && Placeable == nullptr && FActorFactoryAssetProxy::GetFactoryForAssetObject(Object) != nullptr)
				{
					Placeable = Object;
				}
			}
			TArray<TWeakObjectPtr<UObject>>& Made = Placeable != nullptr ? DragOutImported : DragOutUnplaceable;
			for (UObject* Object : Task->GetObjects())
			{
				if (Object != nullptr)
				{
					Made.Add(Object);
				}
			}
			if (Placeable != nullptr)
			{
				DragOutAssets.Emplace(Placeable);
			}
		}
	}
	OutAssets.Append(DragOutAssets);
}

void UUnrealCanvasDropBinding::HandleLevelActorAdded(AActor* Actor)
{
	bDragOutPlacedActor = true;
}

bool UUnrealCanvasDropBinding::TickDragOut(float DeltaTime)
{
	const TSharedPtr<FDragDropOperation> Operation = DragOut.Pin();
	if (Operation.IsValid() && FSlateApplication::IsInitialized() && FSlateApplication::Get().GetDragDroppingContent() == Operation)
	{
		if (DragOutDecorator.IsValid())
		{
			DragOutDecorator->MoveWindowTo(FSlateApplication::Get().GetCursorPos() + UnrealCanvasDropPathDefs::DecoratorOffset);
		}
		return true;
	}

	// Returning false removes this ticker.
	DragOutTicker.Reset();
	EndDragOut();
	return false;
}

void UUnrealCanvasDropBinding::EndDragOut()
{
	if (GEditor)
	{
		if (UEditorAssetSubsystem* EditorAssets = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>())
		{
			EditorAssets->GetOnExtractAssetFromFile().Remove(ExtractAssetHandle);
		}
		GEditor->OnLevelActorAdded().Remove(ActorAddedHandle);
	}
	ExtractAssetHandle.Reset();
	ActorAddedHandle.Reset();
	if (DragOutDecorator.IsValid())
	{
		DragOutDecorator->RequestDestroyWindow();
		DragOutDecorator.Reset();
	}

	// The viewport imports while the cursor is over it, before anything is dropped. A drag that then went elsewhere,
	// or was let go of, leaves nothing behind, and neither does an import the level was never given.
	TArray<UObject*> Unused;
	const auto CollectLive = [&Unused](const TArray<TWeakObjectPtr<UObject>>& Made)
	{
		for (const TWeakObjectPtr<UObject>& Imported : Made)
		{
			if (UObject* Object = Imported.Get())
			{
				Unused.Add(Object);
			}
		}
	};
	CollectLive(DragOutUnplaceable);
	if (!bDragOutPlacedActor)
	{
		CollectLive(DragOutImported);
	}
	if (!Unused.IsEmpty())
	{
		ObjectTools::DeleteObjects(Unused, /*bShowConfirmation*/ false);
	}

	DragOut.Reset();
	DragOutFiles.Reset();
	DragOutFolder.Reset();
	DragOutAssets.Reset();
	DragOutImported.Reset();
	DragOutUnplaceable.Reset();
	bDragOutImportTried = false;
	bDragOutPlacedActor = false;

	if (const TSharedPtr<SUnrealCanvasDropPathTap> PanelWidget = Panel.Pin())
	{
		PanelWidget->DispatchPageEvent(UnrealCanvasDropPathDefs::DragOutEndEvent, TEXT("{}"));
	}
}

void UUnrealCanvasDropBinding::SetDraggedFiles(const TArray<FString>& InFiles)
{
	Files = InFiles;
	CapturedAt = FPlatformTime::Seconds();
}

void UUnrealCanvasDropBinding::SetPanel(const TSharedRef<SUnrealCanvasDropPathTap>& InPanel)
{
	Panel = InPanel;
}

void SUnrealCanvasDropPathTap::Construct(const FArguments& InArgs)
{
	Binding = InArgs._Binding;
	const TSharedRef<SWidget> Content = InArgs._Content.Widget;
	// The panel wraps its browser directly (UnrealCanvasPanel.cpp), and that is the page events go to.
	if (Content->GetType() == FName("SWebBrowser"))
	{
		Browser = StaticCastSharedRef<SWebBrowser>(Content);
	}
	ChildSlot
	[
		Content
	];
	if (UUnrealCanvasDropBinding* B = Binding.Get())
	{
		B->SetPanel(SharedThis(this));
	}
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

FReply SUnrealCanvasDropPathTap::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	const TSharedPtr<FDragDropOperation> Operation = DragDropEvent.GetOperation();
	if (Operation.IsValid() && !Operation->IsExternalOperation() && Browser.IsValid()
		&& !AssetUtil::ExtractAssetDataFromDrag(Operation).IsEmpty())
	{
		return FReply::Handled();
	}
	return SCompoundWidget::OnDragOver(MyGeometry, DragDropEvent);
}

FReply SUnrealCanvasDropPathTap::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	const TSharedPtr<FDragDropOperation> Operation = DragDropEvent.GetOperation();
	if (!Operation.IsValid() || Operation->IsExternalOperation() || !Browser.IsValid())
	{
		return SCompoundWidget::OnDrop(MyGeometry, DragDropEvent);
	}
	const TArray<FAssetData> Assets = AssetUtil::ExtractAssetDataFromDrag(Operation);
	if (Assets.IsEmpty())
	{
		return SCompoundWidget::OnDrop(MyGeometry, DragDropEvent);
	}

	TArray<TSharedPtr<FJsonValue>> Entries;
	for (const FAssetData& Asset : Assets)
	{
		const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("objectPath"), Asset.GetSoftObjectPath().ToString());
		Entry->SetStringField(TEXT("classPath"), Asset.AssetClassPath.ToString());
		Entry->SetStringField(TEXT("name"), Asset.AssetName.ToString());
		Entries.Add(MakeShared<FJsonValueObject>(Entry));
	}

	// The drop point as a fraction of the panel: the page scales it by its own size, which is in CSS pixels.
	const FVector2D Local = MyGeometry.AbsoluteToLocal(DragDropEvent.GetScreenSpacePosition());
	const FVector2D Size = MyGeometry.GetLocalSize();
	const TSharedRef<FJsonObject> Detail = MakeShared<FJsonObject>();
	Detail->SetArrayField(TEXT("assets"), Entries);
	Detail->SetNumberField(TEXT("u"), Size.X > 0.0 ? Local.X / Size.X : 0.5);
	Detail->SetNumberField(TEXT("v"), Size.Y > 0.0 ? Local.Y / Size.Y : 0.5);
	DispatchPageEvent(UnrealCanvasDropPathDefs::AssetDropEvent, UnrealCanvasDropPathDefs::ToJson(Detail));
	return FReply::Handled();
}

void SUnrealCanvasDropPathTap::DispatchPageEvent(const TCHAR* EventName, const FString& Detail) const
{
	if (const TSharedPtr<SWebBrowser> Page = Browser.Pin())
	{
		Page->ExecuteJavascript(FString::Printf(TEXT("window.dispatchEvent(new CustomEvent('%s',{detail:%s}));"), EventName, *Detail));
	}
}
