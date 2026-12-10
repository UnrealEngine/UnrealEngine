// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "View/MVVMViewModelKeeper.h"

#if WITH_EDITOR

#include "Blueprint/UserWidget.h"
#include "Editor/EditorEngineDelegates.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "View/MVVMView.h"
#include "View/MVVMViewClass.h"

DEFINE_LOG_CATEGORY_STATIC(LogMVVMViewModelKeeper, Log, All);

namespace UE::MVVM::Private
{

TUniquePtr<FViewModelKeeper> ViewModelKeeper;

namespace ViewModelKeeperUtils
{

bool IsPIEWidget(const UUserWidget* UserWidget)
{
	const UWorld* World = UserWidget ? UserWidget->GetWorld() : nullptr;
	return World && World->WorldType == EWorldType::PIE && !UserWidget->IsDesignTime();
}

// A rebuild in place also creates the user widgets inside the rebuilt widget anew.
bool IsInLiveRebuild(const UUserWidget* UserWidget)
{
	for (; UserWidget; UserWidget = UserWidget->GetTypedOuter<UUserWidget>())
	{
		if (UUserWidget::IsLiveRebuildInProgress(UserWidget))
		{
			return true;
		}
	}
	return false;
}

// Names a widget by the user widgets it is nested in, since a rebuild in place puts nested widgets in a widget tree of another name.
FString GetWidgetKey(const UUserWidget& UserWidget)
{
	const UUserWidget* OuterWidget = UserWidget.GetTypedOuter<UUserWidget>();
	return OuterWidget ? GetWidgetKey(*OuterWidget) + TEXT("/") + UserWidget.GetName() : UserWidget.GetPathName();
}

// A widget has a view per class of its hierarchy with bindings, and the class that owns a view class keeps its name through a compile.
TPair<FString, FName> GetViewKey(const UMVVMView& View, const UUserWidget& UserWidget)
{
	const UMVVMViewClass* ViewClass = View.GetViewClass();
	return { GetWidgetKey(UserWidget), ViewClass ? ViewClass->GetOuter()->GetFName() : NAME_None };
}

} // namespace ViewModelKeeperUtils

FViewModelKeeper::FViewModelKeeper()
{
	ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddRaw(this, &FViewModelKeeper::HandleObjectsReplaced);
	EndPIEHandle = UE::Editor::PIE::OnEnd.AddLambda([this](const bool)
	{
		Reset();
	});
}

FViewModelKeeper::~FViewModelKeeper()
{
	FTSTicker::RemoveTicker(NextTickHandle);
	FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
	UE::Editor::PIE::OnEnd.Remove(EndPIEHandle);
}

void FViewModelKeeper::Keep(const UMVVMView& View, bool bForCompile)
{
	const UUserWidget* UserWidget = View.GetTypedOuter<UUserWidget>();
	const TPair<FString, FName> Key = ViewModelKeeperUtils::GetViewKey(View, *UserWidget);

	// Pre-compile is broadcast once per blueprint of a compile batch, so a view kept for its widget may be kept again for its viewmodel.
	FKeptView& Kept = KeptViews.FindOrAdd(Key);
	Kept.WidgetPath = UserWidget->GetPathName();
	Kept.bForCompile |= bForCompile;
	for (const FMVVMView_Source& ViewSource : View.GetSources())
	{
		// A viewmodel that game code cleared stays cleared.
		const FMVVMViewClass_Source& ClassSource = View.GetViewClass()->GetSource(ViewSource.ClassKey);
		if (!ClassSource.IsViewModel() || (!ViewSource.Source && !ViewSource.bSetManually))
		{
			continue;
		}

		const bool bAlreadyKept = Kept.ViewModels.ContainsByPredicate([&ClassSource, &ViewSource](const FKeptViewModel& KeptViewModel)
		{
			return KeptViewModel.Name == ClassSource.GetName() && KeptViewModel.ViewModel == ViewSource.Source;
		});
		if (bAlreadyKept)
		{
			continue;
		}

		// Reinstancing clears every reference to an inner object of a replaced widget, so a viewmodel the widget owns waits outside it.
		const bool bOwnedByWidget = ViewSource.Source && ViewSource.Source->GetOuter() == UserWidget;
		if (bForCompile && bOwnedByWidget)
		{
			ViewSource.Source->Rename(nullptr, GetTransientPackage(), REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
		}
		Kept.ViewModels.Add({ ClassSource.GetName(), ViewSource.Source, ViewSource.bSetManually, bOwnedByWidget });
	}

	if (Kept.ViewModels.IsEmpty())
	{
		KeptViews.Remove(Key);
		return;
	}

	UE_LOGF(LogMVVMViewModelKeeper, Verbose, "Keeps %d viewmodels of '%ls' for %ls.", Kept.ViewModels.Num(), *UserWidget->GetPathName(),
		bForCompile ? TEXT("a compile") : TEXT("a widget tree rebuild"));
	if (!NextTickHandle.IsValid())
	{
		NextTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FViewModelKeeper::HandleNextTick));
	}
}

void FViewModelKeeper::HandleBlueprintPreCompile(UBlueprint* Blueprint)
{
	const UClass* CompiledClass = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
	if (!CompiledClass || !UUserWidget::IsLiveEditInPIEEnabled())
	{
		return;
	}

	for (TObjectIterator<UMVVMView> It; It; ++It)
	{
		UMVVMView* View = *It;
		if (!View->IsConstructed() || !View->GetViewClass() || !ViewModelKeeperUtils::IsPIEWidget(View->GetTypedOuter<UUserWidget>()))
		{
			continue;
		}

		// The compile reinstances the view's widget, or a widget it is nested in, whose rebuild creates the nested widget anew.
		bool bWidgetRebuilt = false;
		for (const UUserWidget* Widget = View->GetTypedOuter<UUserWidget>(); Widget && !bWidgetRebuilt; Widget = Widget->GetTypedOuter<UUserWidget>())
		{
			bWidgetRebuilt = Widget->IsA(CompiledClass);
		}

		// The compile reinstances one of the viewmodels: release its bindings before the old instance goes away.
		const bool bViewModelReinstanced = !bWidgetRebuilt && View->GetSources().ContainsByPredicate([CompiledClass](const FMVVMView_Source& ViewSource)
		{
			return ViewSource.Source && ViewSource.Source->IsA(CompiledClass);
		});

		if (bWidgetRebuilt || bViewModelReinstanced)
		{
			Keep(*View, true);
		}
		if (bViewModelReinstanced)
		{
			ViewsToConstruct.Add({ View, View->AreSourcesInitialized(), View->AreBindingsInitialized(), View->AreEventsInitialized() });
			View->Destruct();
		}
	}

	// A view that kept no viewmodel, such as one bound to a nested widget of the compiled class, is constructed again too.
	if (!ViewsToConstruct.IsEmpty() && !NextTickHandle.IsValid())
	{
		NextTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FViewModelKeeper::HandleNextTick));
	}
}

void FViewModelKeeper::HandleObjectsReplaced(const TMap<UObject*, UObject*>& ReplacedObjects)
{
	if (!UUserWidget::IsLiveEditInPIEEnabled())
	{
		return;
	}

	for (const TPair<UObject*, UObject*>& Pair : ReplacedObjects)
	{
		// A view is created by its widget's class, so the replacing widget never takes over the replaced widget's view with its extensions.
		UUserWidget* OldWidget = Cast<UUserWidget>(Pair.Key);
		if (ViewModelKeeperUtils::IsPIEWidget(OldWidget))
		{
			OldWidget->RemoveExtensions<UMVVMView>();
		}
	}
}

bool FViewModelKeeper::HandleNextTick(float DeltaTime)
{
	NextTickHandle.Reset();
	for (const FViewToConstruct& ViewToConstruct : TArray<FViewToConstruct>(MoveTemp(ViewsToConstruct)))
	{
		UMVVMView* View = ViewToConstruct.View.Get();
		if (View && !View->IsConstructed())
		{
			View->Construct();
			// Parts that game code initialized are initialized again, also when the view class does not initialize them on construct.
			if (ViewToConstruct.bSourcesInitialized)
			{
				View->InitializeSources();
			}
			if (ViewToConstruct.bBindingsInitialized)
			{
				View->InitializeBindings();
			}
			if (ViewToConstruct.bEventsInitialized)
			{
				View->InitializeEvents();
			}
		}
	}
	ReturnUntakenViewModels();
	Reset();
	return false;
}

void FViewModelKeeper::HandleViewDestruct(const UMVVMView& View)
{
	const UUserWidget* UserWidget = View.GetTypedOuter<UUserWidget>();
	if (ViewModelKeeperUtils::IsInLiveRebuild(UserWidget) && ViewModelKeeperUtils::IsPIEWidget(UserWidget) && UUserWidget::IsLiveEditInPIEEnabled())
	{
		Keep(View, false);
	}
}

void FViewModelKeeper::HandleUnconstructedViewDestruct(const UMVVMView& View)
{
	ViewsToConstruct.RemoveAll([&View](const FViewToConstruct& ViewToConstruct)
	{
		return ViewToConstruct.View.Get() == &View;
	});
}

bool FViewModelKeeper::TakeViewModel(const UMVVMView& View, const FMVVMViewClass_Source& ClassSource, bool bSetManually, UObject*& OutViewModel)
{
	OutViewModel = nullptr;
	if (KeptViews.IsEmpty() || (bSetManually && !ClassSource.CanBeSet()))
	{
		return false;
	}

	UUserWidget* UserWidget = View.GetTypedOuter<UUserWidget>();
	FKeptView* Kept = KeptViews.Find(ViewModelKeeperUtils::GetViewKey(View, *UserWidget));
	if (!Kept || (!Kept->bForCompile && !ViewModelKeeperUtils::IsInLiveRebuild(UserWidget)))
	{
		return false;
	}

	// A viewmodel of another class stays kept, so it goes back into its widget.
	const UClass* SourceClass = ClassSource.GetSourceClass();
	const int32 Index = Kept->ViewModels.IndexOfByPredicate([&ClassSource, SourceClass, bSetManually](const FKeptViewModel& KeptViewModel)
	{
		return KeptViewModel.Name == ClassSource.GetName() && KeptViewModel.bSetManually == bSetManually
			&& (!KeptViewModel.ViewModel || (IsValid(KeptViewModel.ViewModel) && SourceClass && KeptViewModel.ViewModel->IsA(SourceClass)));
	});
	if (Index == INDEX_NONE)
	{
		return false;
	}

	const FKeptViewModel KeptViewModel = Kept->ViewModels[Index];
	Kept->ViewModels.RemoveAtSwap(Index);
	if (KeptViewModel.bOwnedByWidget && KeptViewModel.ViewModel->GetOuter() != UserWidget)
	{
		KeptViewModel.ViewModel->Rename(nullptr, UserWidget, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
	}
	UE_LOGF(LogMVVMViewModelKeeper, Verbose, "'%ls' takes the kept viewmodel '%ls'.", *UserWidget->GetPathName(), *ClassSource.GetName().ToString());
	OutViewModel = KeptViewModel.ViewModel;
	return true;
}

void FViewModelKeeper::ReturnUntakenViewModels()
{
	for (const TPair<TPair<FString, FName>, FKeptView>& Kept : KeptViews)
	{
		UUserWidget* Widget = nullptr;
		for (const FKeptViewModel& KeptViewModel : Kept.Value.ViewModels)
		{
			if (!KeptViewModel.bOwnedByWidget || !IsValid(KeptViewModel.ViewModel) || KeptViewModel.ViewModel->GetOuter() != GetTransientPackage())
			{
				continue;
			}

			Widget = Widget ? Widget : FindObject<UUserWidget>(nullptr, *Kept.Value.WidgetPath);
			if (IsValid(Widget))
			{
				UE_LOGF(LogMVVMViewModelKeeper, Verbose, "Returns the viewmodel '%ls' that no view took to '%ls'.", *KeptViewModel.Name.ToString(),
					*Kept.Value.WidgetPath);
				KeptViewModel.ViewModel->Rename(nullptr, Widget, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
			}
		}
	}
}

void FViewModelKeeper::Reset()
{
	UE_CLOGF(!KeptViews.IsEmpty(), LogMVVMViewModelKeeper, Verbose, "Forgets the viewmodels kept for %d views.", KeptViews.Num());
	FTSTicker::RemoveTicker(NextTickHandle);
	NextTickHandle.Reset();
	KeptViews.Reset();
	ViewsToConstruct.Reset();
}

void FViewModelKeeper::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (TPair<TPair<FString, FName>, FKeptView>& Kept : KeptViews)
	{
		for (FKeptViewModel& KeptViewModel : Kept.Value.ViewModels)
		{
			Collector.AddReferencedObject(KeptViewModel.ViewModel);
		}
	}
}

FString FViewModelKeeper::GetReferencerName() const
{
	return TEXT("UE::MVVM::Private::FViewModelKeeper");
}

} // namespace UE::MVVM::Private

#endif // WITH_EDITOR
