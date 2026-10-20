// Copyright Epic Games, Inc. All Rights Reserved.

#include "PixelInspector.h"
#include "PixelInspectorSampler.h"
#include "Modules/ModuleManager.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Styling/CoreStyle.h"
#include "SlateOptMacros.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "PixelInspectorView.h"
#include "PixelInspectorStyle.h"
#include "UnrealClient.h"

#include "EngineGlobals.h"
#include "EditorViewportClient.h"
#include "Editor.h"
#include "PropertyEditorModule.h"
#include "IDetailsView.h"
#include "LevelEditor.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "SceneView.h"

#define MINIMUM_TICK_BETWEEN_CREATE_REQUEST 10
#define LOCTEXT_NAMESPACE "PixelInspector"


namespace PixelInspector
{
	SPixelInspector::SPixelInspector()
	{
		DisplayResult = nullptr;
		LastViewportInspectionPosition = FIntPoint(-1, -1);
		LastViewportId = 0;
		LastViewportInspectionSize = FIntPoint(1, 1);

		TickSinceLastCreateRequest = 0;

		OnLevelActorDeletedDelegateHandle = GEngine->OnLevelActorDeleted().AddRaw(this, &SPixelInspector::OnLevelActorDeleted);
		OnEditorCloseHandle = GEditor->OnEditorClose().AddRaw(this, &SPixelInspector::ReleaseRessource);

		FLevelEditorModule& LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>(FName(TEXT("LevelEditor")));
		OnRedrawViewportHandle = LevelEditor.OnRedrawLevelEditingViewports().AddRaw(this, &SPixelInspector::OnRedrawViewport);

		OnApplicationPreInputKeyDownListenerHandle = FSlateApplication::Get().OnApplicationPreInputKeyDownListener().AddRaw(this, &SPixelInspector::OnApplicationPreInputKeyDownListener);
		
		SetPixelInspectorState(false);
	}

	SPixelInspector::~SPixelInspector()
	{
		ReleaseRessource();
	}
	
	void SPixelInspector::OnApplicationPreInputKeyDownListener(const FKeyEvent& InKeyEvent)
	{
		if (InKeyEvent.GetKey() == EKeys::Escape && (bIsPixelInspectorEnable))
		{
			// disable the pixel inspector
			SetPixelInspectorState(false);
		}
	}
	
	void SPixelInspector::OnWindowClosed()
	{
		if(bIsPixelInspectorEnable)
		{
			SetPixelInspectorState(false);

			// We need to invalide the draw as the pixel inspector message is left on from the last draw
			GEditor->RedrawLevelEditingViewports();
		}
	}
	
	void SPixelInspector::ReleaseRessource()
	{
		SetPixelInspectorState(false);

		if (DisplayResult != nullptr)
		{
			DisplayResult->RemoveFromRoot();
			DisplayResult->ClearFlags(RF_Standalone);
			DisplayResult = nullptr;
		}

		ReleaseAllRequests();
		Sampler.Reset();

		if (OnLevelActorDeletedDelegateHandle.IsValid())
		{
			GEngine->OnLevelActorDeleted().Remove(OnLevelActorDeletedDelegateHandle);
			OnLevelActorDeletedDelegateHandle = FDelegateHandle();
		}

		if (OnEditorCloseHandle.IsValid())
		{
			GEditor->OnEditorClose().Remove(OnEditorCloseHandle);
			OnEditorCloseHandle = FDelegateHandle();
		}

		if (OnRedrawViewportHandle.IsValid())
		{
			FLevelEditorModule& LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>(FName(TEXT("LevelEditor")));
			LevelEditor.OnRedrawLevelEditingViewports().Remove(OnRedrawViewportHandle);
			OnRedrawViewportHandle = FDelegateHandle();
		}

		if (OnApplicationPreInputKeyDownListenerHandle.IsValid())
		{
			FSlateApplication::Get().OnApplicationPreInputKeyDownListener().Remove(OnApplicationPreInputKeyDownListenerHandle);
			OnApplicationPreInputKeyDownListenerHandle = FDelegateHandle();
		}

		if (DisplayDetailsView.IsValid())
		{
			DisplayDetailsView->SetObject(nullptr);
			DisplayDetailsView = nullptr;
		}
	}

	void SPixelInspector::CancelPendingRequest()
	{
		if (Sampler)
		{
			Sampler->Cancel();
		}
	}

	void SPixelInspector::ReleaseAllRequests()
	{
		CancelPendingRequest();
		if (DisplayDetailsView)
		{
			DisplayDetailsView->SetObject(nullptr);
		}
		if (DisplayResult != nullptr)
		{
			DisplayResult->RemoveFromRoot();
			DisplayResult->ClearFlags(RF_Standalone);
			DisplayResult = nullptr;
		}
	}

	void SPixelInspector::OnLevelActorDeleted(AActor* Actor)
	{
		CancelPendingRequest();
	}
	
	void SPixelInspector::OnRedrawViewport(bool bInvalidateHitProxies)
	{
		CancelPendingRequest();
	}

	BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
	void SPixelInspector::Construct(const FArguments& InArgs)
	{
		//Set the LastViewportId to point on the active viewport
		FViewport *ActiveViewport = GEditor->GetActiveViewport();
		for (FEditorViewportClient *EditorViewport : GEditor->GetAllViewportClients())
		{
			if (ActiveViewport == EditorViewport->Viewport)
			{
				if (FSceneViewStateInterface* ViewState = EditorViewport->ViewState.GetForWorld(EditorViewport->GetWorld()))
				{
					LastViewportId = ViewState->GetViewKey();
				}
			}
		}

		TSharedPtr<SBox> InspectorBox;
		//Create the PixelInspector UI
		TSharedPtr<SVerticalBox> VerticalBox = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.Padding(0.0f, 3.0f, 0.0f, 3.0f)
			.AutoWidth()
			[
				SNew(SButton)
				.HAlign(HAlign_Center)
				.ToolTipText(this, &SPixelInspector::GetPixelInspectorEnableButtonTooltipText)
				.OnClicked(this, &SPixelInspector::HandleTogglePixelInspectorEnableButton)
				[
					SNew(SImage)
					.Image(this, &SPixelInspector::GetPixelInspectorEnableButtonBrush)
				]
			]
			+ SHorizontalBox::Slot()
			.Padding(6.0f, 3.0f, 0.0f, 3.0f)
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(STextBlock)
				.MinDesiredWidth(75)
				.Text(this, &SPixelInspector::GetPixelInspectorEnableButtonText)
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 3.0f, 16.0f, 3.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.MinDesiredWidth(75)
				.Text(LOCTEXT("PixelInspector_ViewportIdValue", "Viewport Id"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 3.0f, 0.0f, 3.0f)
			[
				SNew(SNumericEntryBox<uint32>)
				.IsEnabled(false)
				.MinDesiredValueWidth(75)
				.Value(this, &SPixelInspector::GetCurrentViewportId)
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 3.0f, 16.0f, 3.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.MinDesiredWidth(75)
				.Text(LOCTEXT("PixelInspector_ViewportCoordinate", "Coordinate"))
				.ToolTipText(LOCTEXT("PixelInspector_ViewportCoordinateTooltip", "Coordinate relative to the inspected viewport"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 3.0f, 8.0f, 3.0f)
			[
				SNew(SNumericEntryBox<int32>)
				.IsEnabled(this, &SPixelInspector::IsPixelInspectorEnable)
				.Value(this, &SPixelInspector::GetCurrentCoordinateX)
				.OnValueChanged(this, &SPixelInspector::SetCurrentCoordinateX)
				.OnValueCommitted(this, &SPixelInspector::SetCurrentCoordinateXCommit)
				.AllowSpin(true)
				.MinValue(0)
				.MaxSliderValue(this, &SPixelInspector::GetMaxCoordinateX)
				.MinDesiredValueWidth(75)
				.Label()
				[
					SNew(SBox)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("CoordinateViewport_X", "X"))
					]
				]
			]
			+ SHorizontalBox::Slot()
			.Padding(0.0f, 3.0f, 8.0f, 3.0f)
			.AutoWidth()
			[
				SNew(SNumericEntryBox<int32>)
				.IsEnabled(this, &SPixelInspector::IsPixelInspectorEnable)
				.Value(this, &SPixelInspector::GetCurrentCoordinateY)
				.OnValueChanged(this, &SPixelInspector::SetCurrentCoordinateY)
				.OnValueCommitted(this, &SPixelInspector::SetCurrentCoordinateYCommit)
				.AllowSpin(true)
				.MinValue(0)
				.MaxSliderValue(this, &SPixelInspector::GetMaxCoordinateY)
				.MinDesiredValueWidth(75)
				.Label()
				[
					SNew(SBox)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("CoordinateViewport_Y", "Y"))
					]
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text_Lambda([this]() { return SamplingError; })
			.Visibility_Lambda([this]() { return SamplingError.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			.AutoWrapText(true)
		]
		+ SVerticalBox::Slot()
		.Padding(0.0f, 12.0f, 0.0f, 3.0f)
		.FillHeight(1.0f)
		[
			SAssignNew(InspectorBox, SBox)
		];

		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.bLockable = false;
		DetailsViewArgs.bShowOptions = false;
		DetailsViewArgs.bUpdatesFromSelection = false;
		DetailsViewArgs.bHideSelectionTip = true;
		DetailsViewArgs.bSearchInitialKeyFocus = false;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		DisplayDetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
		InspectorBox->SetContent(DisplayDetailsView->AsShared());
		//Create a property Detail view
		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("ToolPanel.GroupBorder"))
			[
				SNew(SOverlay)

				// Overlay slot for the main HLOD window area
				+ SOverlay::Slot()
				[
					VerticalBox.ToSharedRef()
				]
			]
		];
		
	}

	END_SLATE_FUNCTION_BUILD_OPTIMIZATION

	FReply SPixelInspector::HandleTogglePixelInspectorEnableButton()
	{
		SetPixelInspectorState(!bIsPixelInspectorEnable);
		if (bIsPixelInspectorEnable)
		{
			if (LastViewportInspectionPosition == FIntPoint(-1, -1))
			{
				//Let the system inspect a pixel so the user can see the UI appear
				LastViewportInspectionPosition = FIntPoint(0, 0);
			}
			//Make sure the viewport is switch to realtime
			SetCurrentViewportInRealtime();
		}
		return FReply::Handled();
	}

	FText SPixelInspector::GetPixelInspectorEnableButtonText() const
	{
		if (bIsPixelInspectorEnable)
		{
			return LOCTEXT("PixelInspector_EnableCheckbox_Inspecting", "Inspecting");
		}

		return LOCTEXT("PixelInspectorMouseHover_EnableCheckbox", "Start Pixel Inspector");
	}

	FText SPixelInspector::GetPixelInspectorEnableButtonTooltipText() const
	{
		if (bIsPixelInspectorEnable)
		{
			return LOCTEXT("PixelInspector_EnableCheckbox_ESC", "Inspecting (ESC to stop)");
		}

		return LOCTEXT("PixelInspectorMouseHover_EnableCheckbox", "Start Pixel Inspector");
	}

	const FSlateBrush* SPixelInspector::GetPixelInspectorEnableButtonBrush() const
	{
		return bIsPixelInspectorEnable ? FPixelInspectorStyle::Get()->GetBrush("PixelInspector.Enabled") : FPixelInspectorStyle::Get()->GetBrush("PixelInspector.Disabled");
	}

	void SPixelInspector::SetCurrentCoordinateXCommit(int32 NewValue, ETextCommit::Type)
	{
		CancelPendingRequest();
		SetCurrentCoordinateX(NewValue);
	}

	void SPixelInspector::SetCurrentCoordinateX(int32 NewValue)
	{
		LastViewportInspectionPosition.X = NewValue;
	}

	void SPixelInspector::SetCurrentCoordinateYCommit(int32 NewValue, ETextCommit::Type)
	{
		CancelPendingRequest();
		SetCurrentCoordinateY(NewValue);
	}
	void SPixelInspector::SetCurrentCoordinateY(int32 NewValue)
	{
		LastViewportInspectionPosition.Y = NewValue;
	}

	void SPixelInspector::SetCurrentCoordinate(FIntPoint NewCoordinate, bool ReleaseAllRequest)
	{
		// Releasing the display here would rebuild the details view while its click handler is still running.
		if (ReleaseAllRequest)
		{
			CancelPendingRequest();
		}
		LastViewportInspectionPosition.X = NewCoordinate.X;
		LastViewportInspectionPosition.Y = NewCoordinate.Y;
	}

	TOptional<int32> SPixelInspector::GetMaxCoordinateX() const
	{
		return LastViewportInspectionSize.X - 1;
	}

	TOptional<int32> SPixelInspector::GetMaxCoordinateY() const
	{
		return LastViewportInspectionSize.Y - 1;
	}

	void SPixelInspector::SetCurrentViewportInRealtime()
	{
		//Force viewport refresh
		for (FEditorViewportClient *EditorViewport : GEditor->GetAllViewportClients())
		{
			if (FSceneViewStateInterface* ViewState = EditorViewport->ViewState.GetForWorld(EditorViewport->GetWorld()))
			{
				if (ViewState->GetViewKey() == LastViewportId)
				{
					if (!EditorViewport->IsRealtime())
					{
						const bool bShouldBeRealtime = true;
						EditorViewport->AddRealtimeOverride(bShouldBeRealtime, LOCTEXT("RealtimeOverrideMessage_PixelInspector", "Pixel Inspector"));
					}
				}
			}
		}
	}

	void SPixelInspector::SetPixelInspectorState(bool bInIsPixelInspectorEnabled)
	{
		bIsPixelInspectorEnable = bInIsPixelInspectorEnabled;
		if (bIsPixelInspectorEnable)
		{
			SamplingError = FText::GetEmpty();
			if (!Sampler)
			{
				Sampler = MakeShared<FPixelSampler>();
			}
		}
		else
		{
			CancelPendingRequest();
			// Freezing inspection must label the displayed snapshot, not a newer pending mouse position.
			FIntPoint DisplayCoordinate;
			if (DisplayResult && DisplayResult->GetContextCoordinate(FinalColorContextGridSize / 2, FinalColorContextGridSize / 2, DisplayCoordinate))
			{
				LastViewportInspectionPosition = DisplayCoordinate;
				LastViewportId = DisplayResult->SampleViewportId;
				LastViewportInspectionSize = DisplayResult->SampleViewportSize;
			}
		}
	}

	void SPixelInspector::SetViewportInformation(int32 ViewportUniqueId, FIntPoint ViewportSize)
	{
		if (static_cast<uint32>(ViewportUniqueId) != LastViewportId || ViewportSize != LastViewportInspectionSize)
		{
			CancelPendingRequest();
		}
		LastViewportId = ViewportUniqueId;
		LastViewportInspectionSize = ViewportSize;
	}

	void SPixelInspector::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
	{
		SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
		TickSinceLastCreateRequest = FMath::Min(TickSinceLastCreateRequest + 1, MINIMUM_TICK_BETWEEN_CREATE_REQUEST);
	}

	void SPixelInspector::CreatePixelInspectorRequest(FVector2D InspectViewportUV, int32 ViewportUniqueId)
	{
		if (!bIsPixelInspectorEnable || !Sampler || Sampler->IsSampling()
			|| TickSinceLastCreateRequest < MINIMUM_TICK_BETWEEN_CREATE_REQUEST)
		{
			return;
		}
		if (InspectViewportUV.X < 0.0 || InspectViewportUV.Y < 0.0 || InspectViewportUV.X >= 1.0 || InspectViewportUV.Y >= 1.0
			|| static_cast<uint32>(ViewportUniqueId) != LastViewportId)
		{
			return;
		}
		// Unsupported view modes are skipped so that hovering them does not stop inspection.
		const FEditorViewportClient* Target = FindViewport(ViewportUniqueId);
		if (!Target || !CanSampleViewport(*Target))
		{
			return;
		}
		// The provider set this viewport pixel before computing its view-relative UV.
		// Use the original pixel so letterboxing and scaling are handled once by the sampler.
		const FString Error = Sampler->Start(ViewportUniqueId, { LastViewportInspectionPosition }, true);
		if (!Error.IsEmpty())
		{
			HandleSamplingError(Error);
		}
		TickSinceLastCreateRequest = 0;
	}

	void SPixelInspector::HandleSamplingError(const FString& Error)
	{
		SetPixelInspectorState(false);
		ReleaseAllRequests();
		SamplingError = FText::FromString(Error);
		GEditor->RedrawLevelEditingViewports();
	}

	void SPixelInspector::ReadBackRequestData()
	{
		if (!Sampler)
		{
			return;
		}
		TArray<FPixelInspectorSample> Samples;
		FString Error;
		switch (Sampler->Poll(Samples, Error))
		{
		case EPixelSampleOutcome::Pending:
		case EPixelSampleOutcome::Stale:
		case EPixelSampleOutcome::TimedOut:
			// Dropped requests are re-issued by the next viewport draw, as before this sampler existed.
			return;
		case EPixelSampleOutcome::Failed:
			HandleSamplingError(Error);
			return;
		case EPixelSampleOutcome::Completed:
			break;
		}
		if (Samples.IsEmpty() || !DisplayDetailsView)
		{
			return;
		}
		if (!DisplayResult)
		{
			DisplayResult = NewObject<UPixelInspectorView>(GetTransientPackage(), NAME_None, RF_Standalone);
			DisplayResult->AddToRoot();
		}
		DisplayResult->SetFromSample(Samples[0]);
		DisplayDetailsView->SetObject(DisplayResult, true);
	}
}

#undef LOCTEXT_NAMESPACE
