// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraComponentDetails.h"
#include "PropertyHandle.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "NiagaraComponent.h"
#include "DetailWidgetRow.h"
#include "NiagaraSimCacheCapture.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/AppStyle.h"
#include "ViewModels/NiagaraParameterViewModel.h"
#include "INiagaraEditorTypeUtilities.h"
#include "NiagaraEditorModule.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SSeparator.h"
#include "Styling/StyleColors.h"
#include "NiagaraEditorStyle.h"
#include "NiagaraScriptSource.h"
#include "NiagaraNodeInput.h"
#include "GameDelegates.h"
#include "IAssetTools.h"
#include "IDetailChildrenBuilder.h"
#include "NiagaraSettings.h"
#include "Widgets/SNiagaraDebugger.h"
#include "Widgets/SNiagaraSystemUserParameters.h"
#include "UserParameters/NiagaraComponentUserParametersBuilder.h"
#include "UserParameters/NiagaraSystemUserParametersBuilder.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraComponentDetails)

#define LOCTEXT_NAMESPACE "NiagaraComponentDetails"

TSharedRef<IDetailCustomization> FNiagaraSystemUserParameterDetails::MakeInstance()
{
	return MakeShared<FNiagaraSystemUserParameterDetails>();
}

void FNiagaraSystemUserParameterDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
	DetailBuilder.GetObjectsBeingCustomized(CustomizedObjects);
	
	TArray<FName> Categories;
	DetailBuilder.GetCategoryNames(Categories);

	for(FName& CategoryName : Categories)
	{
		DetailBuilder.HideCategory(CategoryName);
	}
	
	static const FName ParamCategoryName = TEXT("NiagaraSystem_UserParameters");

	if(CustomizedObjects.Num() == 1 && CustomizedObjects[0]->IsA<UNiagaraSystem>())
	{
		System = Cast<UNiagaraSystem>(CustomizedObjects[0]);
		IDetailCategoryBuilder& InputParamCategory = DetailBuilder.EditCategory(ParamCategoryName, LOCTEXT("ParamCategoryName", "User Parameters"), ECategoryPriority::Important);
		TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = TNiagaraViewModelManager<UNiagaraSystem, FNiagaraSystemViewModel>::GetExistingViewModelForObject(System.Get());
		ensure(SystemViewModel.IsValid());
		TSharedRef<FNiagaraSystemUserParameterBuilder> SystemUserParameterBuilder = MakeShared<FNiagaraSystemUserParameterBuilder>(SystemViewModel, ParamCategoryName);
		InputParamCategory.AddCustomBuilder(SystemUserParameterBuilder);
		TSharedRef<SWidget> AdditionalHeaderWidgets = SystemUserParameterBuilder->GetAdditionalHeaderWidgets();
		InputParamCategory.HeaderContent(AdditionalHeaderWidgets);
	}
}

TSharedRef<IDetailCustomization> FNiagaraComponentDetails::MakeInstance()
{
	return MakeShareable(new FNiagaraComponentDetails);
}

FNiagaraComponentDetails::~FNiagaraComponentDetails()
{
	if (GEngine)
	{
		GEngine->OnWorldDestroyed().RemoveAll(this);
	}

	for (const TWeakObjectPtr<UNiagaraSimCache>& WeakSimCache : CapturedCaches)
	{
		if (UNiagaraSimCache* SimCache = WeakSimCache.Get())
		{
			SimCache->MarkAsGarbage();
		}
	}

	FGameDelegates::Get().GetEndPlayMapDelegate().RemoveAll(this);
}

void FNiagaraComponentDetails::OnPiEEnd()
{
	UE_LOGF(LogNiagaraEditor, Log, "onPieEnd");
	if (Component.IsValid())
	{
		if (Component->GetOutermost()->HasAnyPackageFlags(PKG_PlayInEditor))
		{
			UE_LOGF(LogNiagaraEditor, Log, "onPieEnd - has package flags");
			UWorld* TheWorld = UWorld::FindWorldInPackage(Component->GetOutermost());
			if (TheWorld)
			{
				OnWorldDestroyed(TheWorld);
			}
		}
	}
}

void FNiagaraComponentDetails::OnWorldDestroyed(class UWorld* InWorld)
{
	// We have to clear out any temp data interfaces that were bound to the component's package when the world goes away or otherwise
	// we'll report GC leaks..
	if (Component.IsValid())
	{
		if (Component->GetWorld() == InWorld)
		{
			UE_LOGF(LogNiagaraEditor, Log, "OnWorldDestroyed - matched up");
			Builder = nullptr;
		}
	}
}

void FNiagaraComponentDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

	Builder = &DetailBuilder;

	static const FName ParamCategoryName = TEXT("NiagaraComponent_Parameters");
	static const FName ParamUtilitiesName = TEXT("Niagara Utilities");
	static const FName ScriptCategoryName = TEXT("Parameters");

	static bool bFirstTime = true;
	if (bFirstTime)
	{
		const FText DisplayName = LOCTEXT("EffectsSectionName", "Effects");
		TSharedRef<FPropertySection> Section = PropertyModule.FindOrCreateSection("NiagaraComponent", "Effects", DisplayName);
		Section->AddCategory(TEXT("Niagara"));
		Section->AddCategory(ParamCategoryName);
		Section->AddCategory(ParamUtilitiesName); 
		Section->AddCategory(TEXT("Activation"));
		Section->AddCategory(ScriptCategoryName);
		Section->AddCategory(TEXT("Randomness"));
		Section->AddCategory(TEXT("Warmup"));
		bFirstTime = false;
	}

	TSharedPtr<IPropertyHandle> LocalOverridesPropertyHandle = DetailBuilder.GetProperty("OverrideParameters");
	if (LocalOverridesPropertyHandle.IsValid())
	{
		LocalOverridesPropertyHandle->MarkHiddenByCustomization();
	}

	TSharedPtr<IPropertyHandle> TemplateParameterOverridesPropertyHandle = DetailBuilder.GetProperty("TemplateParameterOverrides");
	TemplateParameterOverridesPropertyHandle->MarkHiddenByCustomization();

	TSharedPtr<IPropertyHandle> InstanceParameterOverridesPropertyHandle = DetailBuilder.GetProperty("InstanceParameterOverrides");
	InstanceParameterOverridesPropertyHandle->MarkHiddenByCustomization();

	TArray<TSharedPtr<IPropertyHandle>> PropertyHandles { TemplateParameterOverridesPropertyHandle, InstanceParameterOverridesPropertyHandle };

	TArray<TWeakObjectPtr<UObject>> ObjectsCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsCustomized);

	// we override the sort order by specifying the category priority. For same-category, the order of editing decides.
	DetailBuilder.EditCategory("Niagara", FText::GetEmpty(), ECategoryPriority::Important);
	//DetailBuilder.EditCategory(ParamCategoryName, FText::GetEmpty(), ECategoryPriority::TypeSpecific);
	DetailBuilder.EditCategory("Activation", FText::GetEmpty(), ECategoryPriority::TypeSpecific);
	DetailBuilder.EditCategory("Lighting", FText::GetEmpty(), ECategoryPriority::TypeSpecific);
	DetailBuilder.EditCategory("Attachment", FText::GetEmpty(), ECategoryPriority::TypeSpecific);
	DetailBuilder.EditCategory("Randomness", FText::GetEmpty(), ECategoryPriority::TypeSpecific);
	DetailBuilder.EditCategory("Parameters", FText::GetEmpty(), ECategoryPriority::TypeSpecific);
	DetailBuilder.EditCategory("Warmup", FText::GetEmpty(), ECategoryPriority::TypeSpecific);
	DetailBuilder.EditCategory("Materials", FText::GetEmpty(), ECategoryPriority::TypeSpecific);
	
	if (ObjectsCustomized.Num() == 1 && ObjectsCustomized[0]->IsA<UNiagaraComponent>())
	{
		Component = CastChecked<UNiagaraComponent>(ObjectsCustomized[0].Get());
		if (GEngine)
		{
			GEngine->OnWorldDestroyed().AddRaw(this, &FNiagaraComponentDetails::OnWorldDestroyed);
		}

		FGameDelegates::Get().GetEndPlayMapDelegate().AddRaw(this, &FNiagaraComponentDetails::OnPiEEnd);
			
		IDetailCategoryBuilder& InputParamCategory = DetailBuilder.EditCategory(ParamCategoryName, LOCTEXT("ParamCategoryName", "User Parameters"), ECategoryPriority::Important);
		InputParamCategory.AddCustomBuilder(MakeShared<FNiagaraComponentUserParametersNodeBuilder>(Component.Get(), PropertyHandles, ParamCategoryName));
	}
	else if (ObjectsCustomized.Num() > 1)
	{
		IDetailCategoryBuilder& InputParamCategory = DetailBuilder.EditCategory(ParamCategoryName, LOCTEXT("ParamCategoryName", "User Parameters"));
		InputParamCategory.AddCustomRow(LOCTEXT("ParamCategoryName", "User Parameters"))
			.WholeRowContent()
			[
				SNew(STextBlock)
				.TextStyle(FAppStyle::Get(), "SmallText")
				.Text(LOCTEXT("OverrideParameterMultiselectionUnsupported", "Multiple override parameter sets cannot be edited simultaneously."))
			];
	}
	
	IDetailCategoryBuilder& CustomCategory = DetailBuilder.EditCategory(ParamUtilitiesName, FText::GetEmpty(), ECategoryPriority::Important);

	// The frame count feeds the Capture button, so pull it out of its own auto-generated row and inline it beside Capture below.
	TSharedPtr<IPropertyHandle> NumFramesToCaptureHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraComponent, SimCacheDebugNumFramesToCapture));
	if (NumFramesToCaptureHandle.IsValid())
	{
		NumFramesToCaptureHandle->MarkHiddenByCustomization();
	}

	auto MakeIconButton = [](const TAttribute<const FSlateBrush*>& Icon, const TAttribute<FText>& Tooltip, FOnClicked OnClicked) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.OnClicked(OnClicked)
			.ToolTipText(Tooltip)
			.ContentPadding(FMargin(2.0f))
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(Icon)
				.ColorAndOpacity(FSlateColor::UseForeground())
			];
	};

	CustomCategory.AddCustomRow(FText::GetEmpty())
		.WholeRowContent()
		.HAlign(HAlign_Left)
		[
			SNew(SBox)
			.Padding(FMargin(2.0f, 4.0f))
			[
				SNew(SHorizontalBox)

				// Transport controls. The play/pause control is a single toggle driven by the systems' current play state.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					MakeIconButton(
						TAttribute<const FSlateBrush*>::CreateSP(this, &FNiagaraComponentDetails::GetPlayPauseIcon),
						TAttribute<FText>::CreateSP(this, &FNiagaraComponentDetails::GetPlayPauseTooltip),
						FOnClicked::CreateSP(this, &FNiagaraComponentDetails::OnTogglePlayPauseSelectedSystem))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					MakeIconButton(
						FAppStyle::Get().GetBrush("Icons.Toolbar.Stop"),
						LOCTEXT("StopButtonTooltip", "Stop the selected particle systems."),
						FOnClicked::CreateSP(this, &FNiagaraComponentDetails::OnStopSelectedSystem))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					MakeIconButton(
						FAppStyle::Get().GetBrush("Icons.Refresh"),
						LOCTEXT("ResetEmitterButtonTooltip", "Reset the selected particle systems."),
						FOnClicked::CreateSP(this, &FNiagaraComponentDetails::OnResetSelectedSystem))
				]

				// Separator between transport controls and utilities.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 2.0f)
				[
					SNew(SSeparator)
					.Orientation(Orient_Vertical)
				]

				// Debugger.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeIconButton(
						FAppStyle::Get().GetBrush("Debug"),
						LOCTEXT("DebugButtonTooltip", "Open the Niagara Debugger and point it at the first selected particle system."),
						FOnClicked::CreateSP(this, &FNiagaraComponentDetails::OnDebugSelectedSystem))
				]

				// Separator between the debugger and capture controls.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 2.0f)
				[
					SNew(SSeparator)
					.Orientation(Orient_Vertical)
				]

				// Capture, paired with the frame count it consumes.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					MakeIconButton(
						FNiagaraEditorStyle::Get().GetBrush("NiagaraEditor.Debugger.Outliner.Capture"),
						LOCTEXT("CaptureSimCacheButtonToolTip", "Capture a temporary sim cache from the first selected particle system."),
						FOnClicked::CreateSP(this, &FNiagaraComponentDetails::OnCaptureSelectedSystem))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.Text(LOCTEXT("CaptureFramesLabel", "Capture Frames"))
						.Font(IDetailLayoutBuilder::GetDetailFont())
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(SBox)
							.MinDesiredWidth(56.0f)
							[
								SNew(SNumericEntryBox<int32>)
								.AllowSpin(false)
								.MinValue(1)
								.ToolTipText(LOCTEXT("CaptureFramesTooltip", "Number of frames the Capture button records. Defaults to the project setting until overridden; clear with the X to follow the default again."))
								.Value(this, &FNiagaraComponentDetails::GetCaptureFrameCount)
								.OnValueCommitted(this, &FNiagaraComponentDetails::OnCaptureFrameCountCommitted)
							]
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(2.0f, 0.0f, 0.0f, 0.0f)
						[
							SNew(SButton)
							.ButtonStyle(FAppStyle::Get(), "SimpleButton")
							.ToolTipText(LOCTEXT("ClearCaptureFramesTooltip", "Clear the frame count back to the project default."))
							.IsEnabled(this, &FNiagaraComponentDetails::IsCaptureFrameCountSet)
							.OnClicked(this, &FNiagaraComponentDetails::OnClearCaptureFrameCount)
							.ContentPadding(FMargin(1.0f))
							[
								SNew(SBox)
								.WidthOverride(12.0f)
								.HeightOverride(12.0f)
								[
									SNew(SImage)
									.Image(FAppStyle::Get().GetBrush("Icons.X"))
									.ColorAndOpacity(FStyleColors::AccentRed)
								]
							]
						]
					]
				]
			]
		];
}

TOptional<int32> FNiagaraComponentDetails::GetCaptureFrameCount() const
{
	TArray<UNiagaraComponent*> NiagaraComponents = GetSelectedNiagaraComponents();
	if (NiagaraComponents.Num() == 0)
	{
		return TOptional<int32>();
	}

	// An unset override still resolves to a concrete number (the project default), so display that rather than an empty field.
	return NiagaraComponents[0]->SimCacheDebugNumFramesToCapture.Get(GetDefault<UNiagaraSettings>()->QuickSimCacheCaptureFrameCount);
}

bool FNiagaraComponentDetails::IsCaptureFrameCountSet() const
{
	// Reflects whether the component carries an explicit override, not the displayed value, so the clear button only lights up when there is an override to clear.
	TArray<UNiagaraComponent*> NiagaraComponents = GetSelectedNiagaraComponents();
	return NiagaraComponents.Num() > 0 && NiagaraComponents[0]->SimCacheDebugNumFramesToCapture.IsSet();
}

void FNiagaraComponentDetails::OnCaptureFrameCountCommitted(int32 NewValue, ETextCommit::Type CommitType)
{
	for (UNiagaraComponent* NiagaraComponent : GetSelectedNiagaraComponents())
	{
		NiagaraComponent->SimCacheDebugNumFramesToCapture = FMath::Max(1, NewValue);
	}
}

FReply FNiagaraComponentDetails::OnClearCaptureFrameCount()
{
	for (UNiagaraComponent* NiagaraComponent : GetSelectedNiagaraComponents())
	{
		NiagaraComponent->SimCacheDebugNumFramesToCapture.Reset();
	}

	return FReply::Handled();
}

TArray<UNiagaraComponent*> FNiagaraComponentDetails::GetSelectedNiagaraComponents() const
{
	TArray<UNiagaraComponent*> NiagaraComponents;
	if (!Builder)
	{
		return NiagaraComponents;
	}

	for (const TWeakObjectPtr<UObject>& WeakSelectedObject : Builder->GetSelectedObjects())
	{
		UObject* SelectedObject = WeakSelectedObject.Get();
		if (!SelectedObject)
		{
			continue;
		}

		if (AActor* Actor = Cast<AActor>(SelectedObject))
		{
			for (UActorComponent* ActorComponent : Actor->GetComponents())
			{
				if (UNiagaraComponent* NiagaraComponent = Cast<UNiagaraComponent>(ActorComponent))
				{
					NiagaraComponents.AddUnique(NiagaraComponent);
				}
			}
		}
		else if (UNiagaraComponent* NiagaraComponent = Cast<UNiagaraComponent>(SelectedObject))
		{
			NiagaraComponents.AddUnique(NiagaraComponent);
		}
	}

	return NiagaraComponents;
}

FReply FNiagaraComponentDetails::OnTogglePlayPauseSelectedSystem()
{
	// Drive the whole selection from the first system's state so they toggle together.
	const bool bPause = AreSelectedSystemsPlaying();
	for (UNiagaraComponent* NiagaraComponent : GetSelectedNiagaraComponents())
	{
		if (bPause)
		{
			NiagaraComponent->SetPaused(true);
		}
		else
		{
			NiagaraComponent->SetPaused(false);
			NiagaraComponent->Activate(false);
		}
	}

	return FReply::Handled();
}

bool FNiagaraComponentDetails::AreSelectedSystemsPlaying() const
{
	TArray<UNiagaraComponent*> NiagaraComponents = GetSelectedNiagaraComponents();
	if (NiagaraComponents.Num() == 0)
	{
		return false;
	}

	const UNiagaraComponent* NiagaraComponent = NiagaraComponents[0];
	return NiagaraComponent->IsActive() && !NiagaraComponent->IsPaused();
}

const FSlateBrush* FNiagaraComponentDetails::GetPlayPauseIcon() const
{
	return FNiagaraEditorStyle::Get().GetBrush(AreSelectedSystemsPlaying()
		? "NiagaraEditor.Debugger.PauseIcon"
		: "NiagaraEditor.Debugger.PlayIcon");
}

FText FNiagaraComponentDetails::GetPlayPauseTooltip() const
{
	return AreSelectedSystemsPlaying()
		? LOCTEXT("PauseButtonTooltip", "Pause the selected particle systems.")
		: LOCTEXT("PlayButtonTooltip", "Play the selected particle systems.");
}

FReply FNiagaraComponentDetails::OnStopSelectedSystem()
{
	// Kill the system outright rather than letting existing particles play out, so Play is immediately available to restart it.
	for (UNiagaraComponent* NiagaraComponent : GetSelectedNiagaraComponents())
	{
		NiagaraComponent->DeactivateImmediate();
	}

	return FReply::Handled();
}

FReply FNiagaraComponentDetails::OnResetSelectedSystem()
{
	// GetSelectedNiagaraComponents returns its own array, so ReregisterComponent mutating the actor's component list is safe to iterate over.
	for (UNiagaraComponent* NiagaraComponent : GetSelectedNiagaraComponents())
	{
		NiagaraComponent->Activate(true);
		NiagaraComponent->ReregisterComponent();
	}

	return FReply::Handled();
}

FReply FNiagaraComponentDetails::OnDebugSelectedSystem()
{
	TArray<UNiagaraComponent*> NiagaraComponents = GetSelectedNiagaraComponents();
	if (NiagaraComponents.Num() > 0)
	{
#if WITH_NIAGARA_DEBUGGER
		SNiagaraDebugger::InvokeDebugger(NiagaraComponents[0]);
#endif
	}

	return FReply::Handled();
}

FReply FNiagaraComponentDetails::OnCaptureSelectedSystem()
{
	TArray<UNiagaraComponent*> NiagaraComponents = GetSelectedNiagaraComponents();
	UNiagaraComponent* NiagaraComponentToUse = NiagaraComponents.Num() > 0 ? NiagaraComponents[0] : nullptr;

	if (NiagaraComponentToUse)
	{
		TSharedPtr<FNiagaraSimCacheCapture> SimCacheCapture = MakeShared<FNiagaraSimCacheCapture>();
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		SimCache->SetFlags(RF_Transient);
		CapturedCaches.Emplace(SimCache);

		FNiagaraSimCacheCaptureParameters CaptureParameters;
		CaptureParameters.CaptureRate = 1;
		// A value of 0 would capture until completion. Since this can apply broadly, looping systems would not finish capturing, so don't go below 1.
		CaptureParameters.NumFrames = FMath::Max(1, NiagaraComponentToUse->SimCacheDebugNumFramesToCapture.Get(GetDefault<UNiagaraSettings>()->QuickSimCacheCaptureFrameCount));
		CaptureParameters.bCaptureAllFramesImmediatly = false;
		
		if(NiagaraComponentToUse->GetWorld())
		{
			SimCacheCapture->OnCaptureComplete().AddLambda(
			[SimCacheCapture, this](UNiagaraSimCache* CapturedSimCache)
			{
				if(CapturedSimCache)
				{
					GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(CapturedSimCache, EToolkitMode::Standalone);
				}
			});
			SimCacheCapture->CaptureNiagaraSimCache(SimCache, FNiagaraSimCacheCreateParameters::CreateForDebugging(), NiagaraComponentToUse, CaptureParameters);
		}

		
		return FReply::Handled();
	}

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
