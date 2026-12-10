// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Templates/UniquePtr.h"
#include "UObject/GCObject.h"
#include "UObject/WeakObjectPtr.h"

class UBlueprint;
class UMVVMView;
struct FMVVMViewClass_Source;

namespace UE::MVVM::Private
{

/**
 * While UMG.Editor.LiveEditInPIE is on, hands the viewmodels of a PIE view to the view of the widget that replaces it after a widget
 * blueprint compile, and to the same view constructed again by a live widget tree rebuild.
 * Views whose viewmodel blueprint compiles are destructed before the compile and constructed again on the next core ticker pass.
 */
class FViewModelKeeper : public FGCObject
{
public:
	FViewModelKeeper();
	virtual ~FViewModelKeeper() override;

	void HandleBlueprintPreCompile(UBlueprint* Blueprint);

	/** Records the viewmodels of a PIE view destructed by a live rebuild of its widget or of a widget it is nested in. */
	void HandleViewDestruct(const UMVVMView& View);

	/** Drops a view that waits to be constructed again after its viewmodel's compile, since its widget destructs first. */
	void HandleUnconstructedViewDestruct(const UMVVMView& View);

	/**
	 * Takes the kept viewmodel for a source of a view whose sources initialize; false when none has the source's name and is a valid object
	 * of the source's class. OutViewModel is null for a source set manually to null. A viewmodel its widget owned moves into the view's widget.
	 */
	bool TakeViewModel(const UMVVMView& View, const FMVVMViewClass_Source& ClassSource, bool bSetManually, UObject*& OutViewModel);

	//~ Begin FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject interface

private:
	struct FKeptViewModel
	{
		FName Name;
		TObjectPtr<UObject> ViewModel;
		bool bSetManually = false;
		/** The view's widget owned the viewmodel, so the widget that takes it owns it next. */
		bool bOwnedByWidget = false;
	};

	struct FKeptView
	{
		/** Path of the view's widget, which the widget replacing it after a compile has too. */
		FString WidgetPath;
		TArray<FKeptViewModel> ViewModels;
		/** Kept for a compile, so the replacing view takes them whether or not its widget is being rebuilt. */
		bool bForCompile = false;
	};

	/** A view to construct again, and the parts of it that were initialized, which its class may not initialize on construct. */
	struct FViewToConstruct
	{
		TWeakObjectPtr<UMVVMView> View;
		bool bSourcesInitialized = false;
		bool bBindingsInitialized = false;
		bool bEventsInitialized = false;
	};

	void Keep(const UMVVMView& View, bool bForCompile);
	void HandleObjectsReplaced(const TMap<UObject*, UObject*>& ReplacedObjects);
	/** Runs on the core ticker pass after a record, once the recording compile has reinstanced, collected garbage and broadcast. */
	bool HandleNextTick(float DeltaTime);
	/** Moves the viewmodels that no view took out of the transient package, back into the widget at their widget's path. */
	void ReturnUntakenViewModels();
	void Reset();

	/** One record per view, by the user widgets its widget is nested in and by the class that owns its view class. */
	TMap<TPair<FString, FName>, FKeptView> KeptViews;
	/** Views destructed before a compile of one of their viewmodel blueprints. */
	TArray<FViewToConstruct> ViewsToConstruct;
	FTSTicker::FDelegateHandle NextTickHandle;
	FDelegateHandle ObjectsReplacedHandle;
	FDelegateHandle EndPIEHandle;
};

/** The keeper of the editor session, null outside the editor. */
extern TUniquePtr<FViewModelKeeper> ViewModelKeeper;

} // namespace UE::MVVM::Private

#endif // WITH_EDITOR
