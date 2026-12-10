// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MVVMBlueprintView.h"

#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "EdGraph/EdGraph.h"
#include "K2Node_Variable.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "MVVMBlueprintInstancedViewModel.h"
#include "MVVMBlueprintViewConversionFunction.h"
#include "MVVMBlueprintViewEvent.h"
#include "MVVMBlueprintViewCondition.h"
#include "MVVMWidgetBlueprintExtension_View.h"
#include "WidgetBlueprint.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "View/MVVMViewClass.h"
#include "View/MVVMViewModelContextResolver.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MVVMBlueprintView)


UMVVMBlueprintView::UMVVMBlueprintView()
{
	Settings = CreateDefaultSubobject<UMVVMBlueprintViewSettings>("Settings");
	if (Settings)
	{
		Settings->SetFlags(RF_Transactional);
	}
	CompiledBindingLibraryId = FGuid::NewGuid();
}

FMVVMBlueprintViewModelContext* UMVVMBlueprintView::FindViewModel(FGuid ViewModelId)
{
	return AvailableViewModels.FindByPredicate([ViewModelId](const FMVVMBlueprintViewModelContext& Other)
		{
			return Other.GetViewModelId() == ViewModelId;
		});
}

const FMVVMBlueprintViewModelContext* UMVVMBlueprintView::FindViewModel(FGuid ViewModelId) const
{
	return const_cast<UMVVMBlueprintView*>(this)->FindViewModel(ViewModelId);
}

const FMVVMBlueprintViewModelContext* UMVVMBlueprintView::FindViewModel(FName ViewModel) const
{
	return AvailableViewModels.FindByPredicate([ViewModel](const FMVVMBlueprintViewModelContext& Other)
		{
			return Other.GetViewModelName() == ViewModel;
		});
}

namespace UE::MVVM::Private
{
	static void WalkParentBlueprintViews(const UMVVMBlueprintView* StartView, TFunctionRef<bool(UMVVMBlueprintView* ParentView)> Visitor)
	{
		const UWidgetBlueprint* CurrentBlueprint = StartView->GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint();
		while (CurrentBlueprint)
		{
			UClass* ParentClass = CurrentBlueprint->ParentClass;
			if (!ParentClass)
			{
				break;
			}

			UWidgetBlueprint* ParentBlueprint = Cast<UWidgetBlueprint>(ParentClass->ClassGeneratedBy);
			if (!ParentBlueprint)
			{
				break;
			}

			if (UMVVMWidgetBlueprintExtension_View* ParentExtension = UWidgetBlueprintExtension::GetExtension<UMVVMWidgetBlueprintExtension_View>(ParentBlueprint))
			{
				if (UMVVMBlueprintView* ParentView = ParentExtension->GetBlueprintView())
				{
					if (!Visitor(ParentView))
					{
						return;
					}
				}
			}

			CurrentBlueprint = ParentBlueprint;
		}
	}

	/** The ancestor class where WalkParentBlueprintViews stops when that class has no source blueprint because it is cooked. */
	static const UWidgetBlueprintGeneratedClass* FindCookedAncestorClass(const UMVVMBlueprintView* StartView)
	{
		const UWidgetBlueprint* CurrentBlueprint = StartView->GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint();
		while (CurrentBlueprint && CurrentBlueprint->ParentClass)
		{
			const UClass* ParentClass = CurrentBlueprint->ParentClass;
			const UWidgetBlueprint* ParentBlueprint = Cast<UWidgetBlueprint>(ParentClass->ClassGeneratedBy);
			if (!ParentBlueprint)
			{
				const UWidgetBlueprintGeneratedClass* ParentWidgetClass = Cast<UWidgetBlueprintGeneratedClass>(ParentClass);
				return ParentWidgetClass && ParentWidgetClass->GetPackage()->HasAnyPackageFlags(PKG_Cooked) ? ParentWidgetClass : nullptr;
			}
			CurrentBlueprint = ParentBlueprint;
		}
		return nullptr;
	}

	/**
	 * Viewmodels declared by a cooked widget class and its ancestors. A cooked class has no blueprint view, so they are rebuilt from
	 * the compiled view classes: each viewmodel source gives the name and class, and the viewmodel id is the guid of the generated
	 * property, which widget blueprints cook. A child only compiles a reference to an inherited viewmodel, which needs nothing more.
	 * Cooked classes do not change, so each one is gathered once.
	 */
	static TConstArrayView<FMVVMBlueprintViewModelContext> GetCookedViewModels(const UWidgetBlueprintGeneratedClass* CookedClass)
	{
		static TMap<TWeakObjectPtr<const UClass>, TArray<FMVVMBlueprintViewModelContext>> CookedViewModelsPerClass;
		if (const TArray<FMVVMBlueprintViewModelContext>* CachedViewModels = CookedViewModelsPerClass.Find(CookedClass))
		{
			return *CachedViewModels;
		}

		for (auto It = CookedViewModelsPerClass.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid())
			{
				It.RemoveCurrent();
			}
		}

		TArray<FMVVMBlueprintViewModelContext>& ViewModels = CookedViewModelsPerClass.Add(CookedClass);
		for (const UWidgetBlueprintGeneratedClass* Class = CookedClass; Class; Class = Cast<UWidgetBlueprintGeneratedClass>(Class->GetSuperClass()))
		{
			const UMVVMViewClass* ViewClass = const_cast<UWidgetBlueprintGeneratedClass*>(Class)->GetExtension<UMVVMViewClass>(/*bIncludeSuper*/false);
			if (!ViewClass)
			{
				continue;
			}

			for (const FMVVMViewClass_Source& Source : ViewClass->GetSources())
			{
				if (!Source.IsViewModel() || !Source.GetSourceClass())
				{
					continue;
				}

				// A class also compiles a source for each viewmodel it inherits. Those are gathered with the ancestor class that
				// declares the viewmodel property. The source flags cannot tell them apart: a context reference may be either.
				const FProperty* ViewModelProperty = Class->FindPropertyByName(Source.GetName());
				if (!ViewModelProperty || ViewModelProperty->GetOwnerClass() != Class)
				{
					continue;
				}

				const FGuid ViewModelId = Class->FindBlueprintPropertyGuidFromName(Source.GetName());
				if (!ViewModelId.IsValid())
				{
					continue;
				}

				FMVVMBlueprintViewModelContext ViewModelContext(Source.GetSourceClass(), Source.GetName(), ViewModelId);
				if (ViewModelContext.IsValid())
				{
					ViewModelContext.CreationType = Source.IsOptional() ? EMVVMBlueprintViewModelContextCreationType::Manual : EMVVMBlueprintViewModelContextCreationType::CreateInstance;
					ViewModelContext.bOptional = Source.IsOptional();
					ViewModelContext.bCanRename = false;
					ViewModelContext.bCanEdit = false;
					ViewModelContext.bCanRemove = false;
					ViewModels.Add(MoveTemp(ViewModelContext));
				}
			}
		}
		return ViewModels;
	}

	static TConstArrayView<FMVVMBlueprintViewModelContext> GetCookedAncestorViewModels(const UMVVMBlueprintView* StartView)
	{
		const UWidgetBlueprintGeneratedClass* CookedAncestorClass = FindCookedAncestorClass(StartView);
		return CookedAncestorClass ? GetCookedViewModels(CookedAncestorClass) : TConstArrayView<FMVVMBlueprintViewModelContext>();
	}
}

const FMVVMBlueprintViewModelContext* UMVVMBlueprintView::FindViewModelInHierarchy(FGuid ViewModelId) const
{
	if (const FMVVMBlueprintViewModelContext* LocalContext = FindViewModel(ViewModelId))
	{
		return LocalContext;
	}

	const FMVVMBlueprintViewModelContext* Result = nullptr;
	UE::MVVM::Private::WalkParentBlueprintViews(this, [ViewModelId, &Result](UMVVMBlueprintView* ParentView) -> bool
		{
			Result = ParentView->FindViewModel(ViewModelId);
			return Result == nullptr;
		});
	if (!Result)
	{
		Result = UE::MVVM::Private::GetCookedAncestorViewModels(this).FindByPredicate([ViewModelId](const FMVVMBlueprintViewModelContext& Other)
			{
				return Other.GetViewModelId() == ViewModelId;
			});
	}
	return Result;
}

const FMVVMBlueprintViewModelContext* UMVVMBlueprintView::FindViewModelInHierarchy(FName ViewModelName) const
{
	if (const FMVVMBlueprintViewModelContext* LocalContext = FindViewModel(ViewModelName))
	{
		return LocalContext;
	}

	const FMVVMBlueprintViewModelContext* Result = nullptr;
	UE::MVVM::Private::WalkParentBlueprintViews(this, [ViewModelName, &Result](UMVVMBlueprintView* ParentView) -> bool
		{
			Result = ParentView->FindViewModel(ViewModelName);
			return Result == nullptr;
		});
	if (!Result)
	{
		Result = UE::MVVM::Private::GetCookedAncestorViewModels(this).FindByPredicate([ViewModelName](const FMVVMBlueprintViewModelContext& Other)
			{
				return Other.GetViewModelName() == ViewModelName;
			});
	}
	return Result;
}

TArray<FMVVMBlueprintViewModelContext> UMVVMBlueprintView::GetInheritedViewModels() const
{
	TArray<FMVVMBlueprintViewModelContext> InheritedViewModels;

	TSet<FGuid> LocalViewModelIds;
	for (const FMVVMBlueprintViewModelContext& ViewModelContext : AvailableViewModels)
	{
		LocalViewModelIds.Add(ViewModelContext.GetViewModelId());
	}

	UE::MVVM::Private::WalkParentBlueprintViews(this, [&InheritedViewModels, &LocalViewModelIds](UMVVMBlueprintView* ParentView) -> bool
		{
			for (const FMVVMBlueprintViewModelContext& ViewModelContext : ParentView->GetViewModels())
			{
				if (!LocalViewModelIds.Contains(ViewModelContext.GetViewModelId()))
				{
					FMVVMBlueprintViewModelContext InheritedContext = ViewModelContext;
					InheritedContext.bCanRename = false;
					InheritedContext.bCanEdit = false;
					InheritedContext.bCanRemove = false;
					InheritedViewModels.Add(InheritedContext);
					LocalViewModelIds.Add(ViewModelContext.GetViewModelId());
				}
			}
			return true;
		});

	for (const FMVVMBlueprintViewModelContext& ViewModelContext : UE::MVVM::Private::GetCookedAncestorViewModels(this))
	{
		if (!LocalViewModelIds.Contains(ViewModelContext.GetViewModelId()))
		{
			InheritedViewModels.Add(ViewModelContext);
			LocalViewModelIds.Add(ViewModelContext.GetViewModelId());
		}
	}

	return InheritedViewModels;
}

TArray<FMVVMBlueprintViewBinding> UMVVMBlueprintView::GetInheritedBindings() const
{
	TArray<FMVVMBlueprintViewBinding> InheritedBindings;

	UE::MVVM::Private::WalkParentBlueprintViews(this, [&InheritedBindings](UMVVMBlueprintView* ParentView) -> bool
		{
			InheritedBindings.Append(ParentView->GetBindings());
			return true;
		});

	return InheritedBindings;
}

UMVVMBlueprintView* UMVVMBlueprintView::GetOwnerViewInHierarchy(FGuid ViewModelId)
{
	if (!ViewModelId.IsValid())
	{
		return nullptr;
	}

	if (FindViewModel(ViewModelId))
	{
		return this;
	}

	UMVVMBlueprintView* Result = nullptr;
	UE::MVVM::Private::WalkParentBlueprintViews(this, [ViewModelId, &Result](UMVVMBlueprintView* ParentView) -> bool
		{
			if (ParentView->FindViewModel(ViewModelId))
			{
				Result = ParentView;
				return false;
			}
			return true;
		});
	return Result;
}

void UMVVMBlueprintView::AddViewModel(const FMVVMBlueprintViewModelContext& NewContext)
{
	AvailableViewModels.Add(NewContext);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
	OnViewModelsUpdated.Broadcast();
}

namespace UE::MVVM::Private
{
	bool RemoveViewModelInternal(FGuid ViewModelId, TArray<FMVVMBlueprintViewModelContext>& ViewModelContexts)
	{
		bool bResult = false;
		for (int32 Index = ViewModelContexts.Num() - 1; Index >= 0; --Index)
		{
			if (ViewModelContexts[Index].GetViewModelId() == ViewModelId)
			{
				UMVVMBlueprintInstancedViewModelBase* InstancedViewModel = ViewModelContexts[Index].InstancedViewModel;
				if (InstancedViewModel)
				{
					auto RenameToTransient = [](UObject* ObjectToRename)
					{
						FName TrashName = MakeUniqueObjectName(GetTransientPackage(), ObjectToRename->GetClass(), *FString::Printf(TEXT("TRASH_%s"), *ObjectToRename->GetName()));
						ObjectToRename->Rename(*TrashName.ToString(), GetTransientPackage());
					};
					if (InstancedViewModel->GetGeneratedClass())
					{
						RenameToTransient(InstancedViewModel->GetGeneratedClass());
					}
					RenameToTransient(InstancedViewModel);
				}

				ViewModelContexts.RemoveAt(Index);
				bResult = true;
			}
		}
		return bResult;
	}
}

bool UMVVMBlueprintView::RemoveViewModel(FGuid ViewModelId)
{
	bool bRemoved = UE::MVVM::Private::RemoveViewModelInternal(ViewModelId, AvailableViewModels);
	if (bRemoved)
	{
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
		OnViewModelsUpdated.Broadcast();
	}
	return bRemoved;
}

int32 UMVVMBlueprintView::RemoveViewModels(const TArrayView<FGuid> ViewModelIds)
{
	int32 Count = 0;
	for (const FGuid& ViewModelId : ViewModelIds)
	{
		if (UE::MVVM::Private::RemoveViewModelInternal(ViewModelId, AvailableViewModels))
		{
			++Count;
		}
	}

	if (Count > 0)
	{
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
		OnViewModelsUpdated.Broadcast();
	}
	return Count;
}

bool UMVVMBlueprintView::RenameViewModel(FName OldViewModelName, FName NewViewModelName)
{
	FMVVMBlueprintViewModelContext* ViewModelContext = AvailableViewModels.FindByPredicate([OldViewModelName](const FMVVMBlueprintViewModelContext& Other)
			{
				return Other.GetViewModelName() == OldViewModelName;
			});
	if (ViewModelContext)
	{
		ViewModelContext->ViewModelName = NewViewModelName;

		FBlueprintEditorUtils::ReplaceVariableReferences(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint(), OldViewModelName, NewViewModelName);
		FBlueprintEditorUtils::ValidateBlueprintChildVariables(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint(), NewViewModelName);
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());

		OnViewModelsUpdated.Broadcast();
	}
	return ViewModelContext != nullptr;
}

bool UMVVMBlueprintView::ReparentViewModel(FGuid ViewModelId, const UClass* ViewModelClass)
{
	if (ViewModelClass && ViewModelClass->ImplementsInterface(UNotifyFieldValueChanged::StaticClass()))
	{
		FMVVMBlueprintViewModelContext* ViewModelContext = AvailableViewModels.FindByPredicate([ViewModelId](const FMVVMBlueprintViewModelContext& Other)
			{
				return Other.GetViewModelId() == ViewModelId;
			});
		if (ViewModelContext)
		{
			ViewModelContext->NotifyFieldValueClass = const_cast<UClass*>(ViewModelClass);
			TArray<EMVVMBlueprintViewModelContextCreationType> ValidCreationTypes = UE::MVVM::GetAllowedContextCreationType(ViewModelClass);
			if (!ValidCreationTypes.Contains(ViewModelContext->CreationType))
			{
				if (ensureMsgf(ValidCreationTypes.Num() > 0, TEXT("There is no valid creation type for this class.")))
				{
					ViewModelContext->CreationType = ValidCreationTypes[0];
				}
			}

			FBlueprintEditorUtils::MarkBlueprintAsModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());

			OnViewModelsUpdated.Broadcast();
			return true;
		}
	}
	return false;
}

const FMVVMBlueprintViewBinding* UMVVMBlueprintView::FindBinding(const UWidget* Widget, const FProperty* Property) const
{
	return const_cast<UMVVMBlueprintView*>(this)->FindBinding(Widget, Property);
}

FMVVMBlueprintViewBinding* UMVVMBlueprintView::FindBinding(const UWidget* Widget, const FProperty* Property)
{
	FName WidgetName = Widget->GetFName();
	return Bindings.FindByPredicate([WidgetBlueprint = GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint(), WidgetName, Property](const FMVVMBlueprintViewBinding& Binding)
		{
			return Binding.DestinationPath.GetWidgetName() == WidgetName &&
				Binding.DestinationPath.PropertyPathContains(WidgetBlueprint->GeneratedClass, UE::MVVM::FMVVMConstFieldVariant(Property));
		});
}

void UMVVMBlueprintView::RemoveBindingAt(int32 Index)
{
	if (Bindings.IsValidIndex(Index))
	{
		if (Bindings[Index].Conversion.SourceToDestinationConversion)
		{
			Bindings[Index].Conversion.SourceToDestinationConversion->RemoveWrapperGraph(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
		}
		if (Bindings[Index].Conversion.DestinationToSourceConversion)
		{
			Bindings[Index].Conversion.DestinationToSourceConversion->RemoveWrapperGraph(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
		}

		Bindings.RemoveAt(Index);
		OnBindingsUpdated.Broadcast();

		FBlueprintEditorUtils::MarkBlueprintAsModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
	}
}

void UMVVMBlueprintView::RemoveBinding(const FMVVMBlueprintViewBinding* Binding)
{
	int32 Index = 0;
	for (; Index < Bindings.Num(); ++Index)
	{
		if (&Bindings[Index] == Binding)
		{
			break;
		}
	}

	RemoveBindingAt(Index);
}

const FMVVMBlueprintViewBinding* UMVVMBlueprintView::DuplicateBinding(const FMVVMBlueprintViewBinding* Binding)
{
	// Snapshot the source onto the stack before mutating Bindings. AddDefaulted_GetRef below
	// can reallocate the Bindings array, which would dangle Binding if the caller passed a
	// pointer that lives inside Bindings (e.g. the result of GetBinding(BindingId)).
	const FMVVMBlueprintViewBinding BindingCopy = *Binding;

	FMVVMBlueprintViewBinding& NewBinding = Bindings.AddDefaulted_GetRef();

	// Copy all existing binding properties except the BindingId
	NewBinding = BindingCopy;
	NewBinding.BindingId = FGuid::NewGuid();

	UWidgetBlueprint* WidgetBlueprint = GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint();

	if (UMVVMBlueprintViewConversionFunction* ConversionFunction = BindingCopy.Conversion.SourceToDestinationConversion)
	{
		NewBinding.Conversion.SourceToDestinationConversion = DuplicateObject<UMVVMBlueprintViewConversionFunction>(ConversionFunction, WidgetBlueprint);
		NewBinding.Conversion.SourceToDestinationConversion->RecreateWrapperGraph(WidgetBlueprint);
	}

	if (UMVVMBlueprintViewConversionFunction* ConversionFunction = BindingCopy.Conversion.DestinationToSourceConversion)
	{
		NewBinding.Conversion.DestinationToSourceConversion = DuplicateObject<UMVVMBlueprintViewConversionFunction>(ConversionFunction, WidgetBlueprint);
		NewBinding.Conversion.DestinationToSourceConversion->RecreateWrapperGraph(WidgetBlueprint);
	}

	OnBindingsAdded.Broadcast();
	OnBindingsUpdated.Broadcast();

	FBlueprintEditorUtils::MarkBlueprintAsModified(WidgetBlueprint);

	return &NewBinding;
}

FMVVMBlueprintViewBinding& UMVVMBlueprintView::AddDefaultBinding()
{
	FMVVMBlueprintViewBinding& NewBinding = Bindings.AddDefaulted_GetRef();
	NewBinding.BindingId = FGuid::NewGuid();

	OnBindingsAdded.Broadcast();
	OnBindingsUpdated.Broadcast();

	FBlueprintEditorUtils::MarkBlueprintAsModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());

	return NewBinding;
}

FMVVMBlueprintViewBinding* UMVVMBlueprintView::GetBindingAt(int32 Index)
{
	if (Bindings.IsValidIndex(Index))
	{
		return &Bindings[Index];
	}
	return nullptr;
}

const FMVVMBlueprintViewBinding* UMVVMBlueprintView::GetBindingAt(int32 Index) const
{
	if (Bindings.IsValidIndex(Index))
	{
		return &Bindings[Index];
	}
	return nullptr;
}

FMVVMBlueprintViewBinding* UMVVMBlueprintView::GetBinding(FGuid Id)
{
	return Bindings.FindByPredicate([Id](const FMVVMBlueprintViewBinding& Binding){ return Id == Binding.BindingId; });
}

const FMVVMBlueprintViewBinding* UMVVMBlueprintView::GetBinding(FGuid Id) const
{
	return Bindings.FindByPredicate([Id](const FMVVMBlueprintViewBinding& Binding) { return Id == Binding.BindingId; });
}

UMVVMBlueprintViewEvent* UMVVMBlueprintView::AddDefaultEvent()
{
	UMVVMBlueprintViewEvent* Event = NewObject<UMVVMBlueprintViewEvent>(this);
	AddEvent(Event);

	return Event;
}

void UMVVMBlueprintView::AddEvent(UMVVMBlueprintViewEvent* Event)
{
	Events.Add(Event);

	OnBindingsAdded.Broadcast();
	OnBindingsUpdated.Broadcast();

	FBlueprintEditorUtils::MarkBlueprintAsModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
}

void UMVVMBlueprintView::RemoveEvent(UMVVMBlueprintViewEvent* Event)
{
	if (Events.RemoveAll([Event](TObjectPtr<UMVVMBlueprintViewEvent>& Other){ return Other == Event; }) > 0)
	{
		Event->RemoveWrapperGraph();
		OnBindingsUpdated.Broadcast();

		FBlueprintEditorUtils::MarkBlueprintAsModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
	}
}

void UMVVMBlueprintView::ReplaceEvent(UMVVMBlueprintViewEvent* OldEvent, UMVVMBlueprintViewEvent* NewEvent)
{
	for (TObjectPtr<UMVVMBlueprintViewEvent>& Event : Events)
	{
		if (Event == OldEvent)
		{
			Event = NewEvent;
			OldEvent->RemoveWrapperGraph();
			OnBindingsUpdated.Broadcast();

			FBlueprintEditorUtils::MarkBlueprintAsModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
		}
	}
}

UMVVMBlueprintViewEvent* UMVVMBlueprintView::DuplicateEvent(UMVVMBlueprintViewEvent* Event)
{
	if (Event != nullptr)
	{
		Event->SavePinValues();
	}

	UMVVMBlueprintViewEvent* NewEvent = DuplicateObject<UMVVMBlueprintViewEvent>(Event, this);
	NewEvent->RecreateWrapperGraph();
	
	AddEvent(NewEvent);

	return NewEvent;
}

UMVVMBlueprintViewCondition* UMVVMBlueprintView::AddDefaultCondition()
{
	UMVVMBlueprintViewCondition* Condition = NewObject<UMVVMBlueprintViewCondition>(this);
	AddCondition(Condition);

	return Condition;
}

void UMVVMBlueprintView::AddCondition(UMVVMBlueprintViewCondition* Condition)
{
	Conditions.Add(Condition);

	OnBindingsAdded.Broadcast();
	OnBindingsUpdated.Broadcast();

	FBlueprintEditorUtils::MarkBlueprintAsModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
}

void UMVVMBlueprintView::RemoveCondition(UMVVMBlueprintViewCondition* Condition)
{
	if (Conditions.RemoveAll([Condition](TObjectPtr<UMVVMBlueprintViewCondition>& Other) { return Other == Condition; }) > 0)
	{
		Condition->RemoveWrapperGraph();
		OnBindingsUpdated.Broadcast();

		FBlueprintEditorUtils::MarkBlueprintAsModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
	}
}

void UMVVMBlueprintView::ReplaceCondition(UMVVMBlueprintViewCondition* OldCondition, UMVVMBlueprintViewCondition* NewCondition)
{
	for (TObjectPtr<UMVVMBlueprintViewCondition>& Condition : Conditions)
	{
		if (Condition == OldCondition)
		{
			Condition = NewCondition;
			OldCondition->RemoveWrapperGraph();
			OnBindingsUpdated.Broadcast();

			FBlueprintEditorUtils::MarkBlueprintAsModified(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());
		}
	}
}

UMVVMBlueprintViewCondition* UMVVMBlueprintView::DuplicateCondition(UMVVMBlueprintViewCondition* Condition)
{
	if (Condition != nullptr)
	{
		Condition->SavePinValues();
	}

	UMVVMBlueprintViewCondition* NewCondition = DuplicateObject<UMVVMBlueprintViewCondition>(Condition, this);
	NewCondition->RecreateWrapperGraph();

	AddCondition(NewCondition);

	return NewCondition;
}

TArray<FText> UMVVMBlueprintView::GetBindingMessages(FGuid Id, UE::MVVM::EBindingMessageType InMessageType) const
{
	TArray<FText> Results;

	if (BindingMessages.Contains(Id))
	{
		const TArray<UE::MVVM::FBindingMessage>& AllBindingMessages = BindingMessages[Id];
		for (const UE::MVVM::FBindingMessage& Message : AllBindingMessages)
		{
			if (Message.MessageType == InMessageType)
			{
				Results.Add(Message.MessageText);
			}
		}
	}
	return Results;
}

bool UMVVMBlueprintView::HasBindingMessage(FGuid Id) const
{
	return BindingMessages.Find(Id) != nullptr;
}

bool UMVVMBlueprintView::HasBindingMessage(FGuid Id, UE::MVVM::EBindingMessageType InMessageType) const
{
	if (const TArray<UE::MVVM::FBindingMessage>* FoundBindingMessages = BindingMessages.Find(Id))
	{
		for (const UE::MVVM::FBindingMessage& Message : *FoundBindingMessages)
		{
			if (Message.MessageType == InMessageType)
			{
				return true;
			}
		}
	}

	return false;
}

void UMVVMBlueprintView::AddMessageToBinding(FGuid Id, UE::MVVM::FBindingMessage MessageToAdd)
{
	TArray<UE::MVVM::FBindingMessage>& FoundBindingMessages = BindingMessages.FindOrAdd(Id);
	FoundBindingMessages.Add(MessageToAdd);
}

void UMVVMBlueprintView::ResetBindingMessages()
{
	BindingMessages.Reset();
}

void UMVVMBlueprintView::RecreateGeneratedGraphs()
{
	UWidgetBlueprint* WidgetBlueprint = GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint();

	for (FMVVMBlueprintViewBinding& Binding : Bindings)
	{
		if (UMVVMBlueprintViewConversionFunction* ConversionFunction = Binding.Conversion.SourceToDestinationConversion)
		{
			ConversionFunction->RemoveWrapperGraph(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());

			Binding.Conversion.SourceToDestinationConversion = DuplicateObject<UMVVMBlueprintViewConversionFunction>(ConversionFunction, WidgetBlueprint);
			Binding.Conversion.SourceToDestinationConversion->RecreateWrapperGraph(WidgetBlueprint);
		}

		if (UMVVMBlueprintViewConversionFunction* ConversionFunction = Binding.Conversion.DestinationToSourceConversion)
		{
			ConversionFunction->RemoveWrapperGraph(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint());

			Binding.Conversion.DestinationToSourceConversion = DuplicateObject<UMVVMBlueprintViewConversionFunction>(ConversionFunction, WidgetBlueprint);
			Binding.Conversion.DestinationToSourceConversion->RecreateWrapperGraph(WidgetBlueprint);
		}
	}

	for (UMVVMBlueprintViewEvent* Event : Events)
	{
		if (IsValid(Event))
		{
			Event->RecreateWrapperGraph();
		}

	}

	for (UMVVMBlueprintViewCondition* Condition : Conditions)
	{
		if (IsValid(Condition))
		{
			Condition->RecreateWrapperGraph();
		}
	}
}

void UMVVMBlueprintView::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);	
	if (Ar.IsLoading())
	{
		UMVVMWidgetBlueprintExtension_View* WBPExtensionView = GetOuterUMVVMWidgetBlueprintExtension_View();
		WBPExtensionView->ConditionalPreload();
		if (WBPExtensionView->GetWidgetBlueprint())
		{
			WBPExtensionView->GetWidgetBlueprint()->ConditionalPreload();
		}
		Deprecate();
	}
}

#if WITH_EDITOR
namespace UE::MVVM::Private
{
	enum EConditionPath
	{
		ConditionPath,
		DestinationPath
	};

	template<typename Predicate>
	void ForEachPropertyPath_Update(UMVVMBlueprintView* BlueprintView, Predicate Pred, bool bIsRename)
	{
		auto PredPin = [&Pred](const FMVVMBlueprintPin& Pin) -> TOptional<FMVVMBlueprintPropertyPath>
		{
			if (Pin.UsedPathAsValue())
			{
				FMVVMBlueprintPropertyPath NewPinPath = Pin.GetPath();
				if (Pred(NewPinPath))
				{
					return NewPinPath;
				}
			}
			return TOptional<FMVVMBlueprintPropertyPath>();
		};

		for (FMVVMBlueprintViewBinding& Binding : BlueprintView->GetBindings())
		{
			Pred(Binding.SourcePath);
			Pred(Binding.DestinationPath);
			if (Binding.Conversion.DestinationToSourceConversion)
			{
				Binding.Conversion.DestinationToSourceConversion->ConditionalPreload();
				for (const FMVVMBlueprintPin& Pin : Binding.Conversion.DestinationToSourceConversion->GetPins())
				{
					TOptional<FMVVMBlueprintPropertyPath> NewPath = PredPin(Pin);
					if (NewPath.IsSet())
					{
						// The wrapper graph is renamed in place by OnFieldRenamed. Rebuilding it here runs before the field owner recompiled.
						if (bIsRename)
						{
							Binding.Conversion.DestinationToSourceConversion->Modify();
						}
						const_cast<FMVVMBlueprintPropertyPath&>(Pin.GetPath()) = NewPath.GetValue();
					}
				}
			}
			if (Binding.Conversion.SourceToDestinationConversion)
			{
				Binding.Conversion.SourceToDestinationConversion->ConditionalPreload();
				for (const FMVVMBlueprintPin& Pin : Binding.Conversion.SourceToDestinationConversion->GetPins())
				{
					TOptional<FMVVMBlueprintPropertyPath> NewPath = PredPin(Pin);
					if (NewPath.IsSet())
					{
						if (bIsRename)
						{
							Binding.Conversion.SourceToDestinationConversion->Modify();
						}
						const_cast<FMVVMBlueprintPropertyPath&>(Pin.GetPath()) = NewPath.GetValue();
					}
				}
			}
		}

		for (UMVVMBlueprintViewEvent* Event : BlueprintView->GetEvents())
		{
			if (Event)
			{
				auto PredEventPath = [Event, &Pred, bIsRename](const FMVVMBlueprintPropertyPath& PropertyPath, bool bEventPath)
				{
					FMVVMBlueprintPropertyPath NewPropertyPath = PropertyPath;
					if (Pred(NewPropertyPath))
					{
						if (bIsRename)
						{
							if (bEventPath)
							{
								Event->SetEventPath(NewPropertyPath);
							}
							else
							{
								Event->SetDestinationPath(NewPropertyPath);
							}
						}
						else
						{
							const_cast<FMVVMBlueprintPropertyPath&>(PropertyPath) = NewPropertyPath;
						}
					}
				};

				TArray<TTuple<FMVVMBlueprintPinId, FMVVMBlueprintPropertyPath>> NewPins;
				for (const FMVVMBlueprintPin& Pin : Event->GetPins())
				{
					TOptional<FMVVMBlueprintPropertyPath> NewPath = PredPin(Pin);
					if (NewPath.IsSet())
					{
						NewPins.Emplace(Pin.GetId(), MoveTemp(NewPath.GetValue()));
					}
				}
				PredEventPath(Event->GetEventPath(), true);
				PredEventPath(Event->GetDestinationPath(), false);
				for (TTuple<FMVVMBlueprintPinId, FMVVMBlueprintPropertyPath>& Pin : NewPins)
				{
					if (bIsRename)
					{
						Event->SetPinPath(Pin.Get<0>(), Pin.Get<1>());
					}
					else
					{
						Event->SetPinPathNoGraphGeneration(Pin.Get<0>(), Pin.Get<1>());
					}
				}
			}
		}

		for (UMVVMBlueprintViewCondition* Condition : BlueprintView->GetConditions())
		{
			if (Condition)
			{
				auto PredConditionPath = [Condition, &Pred, bIsRename](const FMVVMBlueprintPropertyPath& PropertyPath, EConditionPath TypePath)
					{
						FMVVMBlueprintPropertyPath NewPropertyPath = PropertyPath;
						if (Pred(NewPropertyPath))
						{
							if (bIsRename)
							{
								if (TypePath == EConditionPath::ConditionPath)
								{
									Condition->SetConditionPath(NewPropertyPath);
								}
								else if (TypePath == EConditionPath::DestinationPath)
								{
									Condition->SetDestinationPath(NewPropertyPath);
								}
							}
							else
							{
								const_cast<FMVVMBlueprintPropertyPath&>(PropertyPath) = NewPropertyPath;
							}
						}
					};

				TArray<TTuple<FMVVMBlueprintPinId, FMVVMBlueprintPropertyPath>> NewPins;
				for (const FMVVMBlueprintPin& Pin : Condition->GetPins())
				{
					TOptional<FMVVMBlueprintPropertyPath> NewPath = PredPin(Pin);
					if (NewPath.IsSet())
					{
						NewPins.Emplace(Pin.GetId(), MoveTemp(NewPath.GetValue()));
					}
				}
				PredConditionPath(Condition->GetConditionPath(), EConditionPath::ConditionPath);
				PredConditionPath(Condition->GetDestinationPath(), EConditionPath::DestinationPath);
				for (TTuple<FMVVMBlueprintPinId, FMVVMBlueprintPropertyPath>& Pin : NewPins)
				{
					if (bIsRename)
					{
						Condition->SetPinPath(Pin.Get<0>(), Pin.Get<1>());
					}
					else
					{
						Condition->SetPinPathNoGraphGeneration(Pin.Get<0>(), Pin.Get<1>());
					}
				}
			}
		}
	}
}

void UMVVMBlueprintView::Deprecate()
{
	for (FMVVMBlueprintViewBinding& Binding : Bindings)
	{
		if (!Binding.BindingId.IsValid())
		{
			Binding.BindingId = FGuid::NewGuid();
		}
	}

	// Cleanup Event and Conditions to prevent BP compilation issues
	for (int32 Index = Conditions.Num() - 1; Index >= 0; --Index)
	{
		UMVVMBlueprintViewCondition* Condition = Conditions[Index];
		if (Condition == nullptr)
		{
			Conditions.RemoveAt(Index);
		}
	}

	for (int32 Index = Events.Num() - 1; Index >= 0; --Index)
	{
		UMVVMBlueprintViewEvent* Event = Events[Index];
		if (Event == nullptr)
		{
			Events.RemoveAt(Index);
		}
	}

	GetOuterUMVVMWidgetBlueprintExtension_View()->ConditionalPreload();
	GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint()->ConditionalPreload();
	UWidgetBlueprint* ThisWidgetBlueprint = GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint();

	// Make sure all bindings uses the skeletal class
	if (GetLinkerCustomVersion(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::MVVMConvertPropertyPathToSkeletalClass)
	{
		for (FMVVMBlueprintViewBinding& Binding : Bindings)
		{
			for (const FMVVMBlueprintFieldPath& FieldPath : Binding.SourcePath.GetFieldPaths())
			{
				const_cast<FMVVMBlueprintFieldPath&>(FieldPath).SetDeprecatedSelfReference(ThisWidgetBlueprint);
			}
			for (const FMVVMBlueprintFieldPath& FieldPath : Binding.DestinationPath.GetFieldPaths())
			{
				const_cast<FMVVMBlueprintFieldPath&>(FieldPath).SetDeprecatedSelfReference(ThisWidgetBlueprint);
			}
		}
	}

	for (FMVVMBlueprintViewBinding& Binding : Bindings)
	{
		Binding.Conversion.DeprecateViewConversionFunction(GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint(), Binding);
	}

	if (GetLinkerCustomVersion(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::MVVMPropertyPathSelf)
	{
		auto DeprecateSelfPath = [ThisWidgetBlueprint](FMVVMBlueprintPropertyPath& Path) -> bool
		{
			Path.GetSource(ThisWidgetBlueprint);
			return true;
		};
		UE::MVVM::Private::ForEachPropertyPath_Update(this, DeprecateSelfPath, false);
	}

	for (FMVVMBlueprintViewModelContext& ViewModelContext : AvailableViewModels)
	{
		if (UMVVMViewModelContextResolver* ResolverObject = ViewModelContext.Resolver)
		{
			if (!ResolverObject->HasAnyFlags(RF_Public))
			{
				ResolverObject->SetFlags(RF_Public);
			}
			if (ResolverObject->GetOuter() == ThisWidgetBlueprint->GetPackage())
			{
				ResolverObject->Rename(nullptr, ThisWidgetBlueprint, REN_DontCreateRedirectors | REN_NonTransactional);
			}
		}
	}
}

void UMVVMBlueprintView::PreSave(FObjectPreSaveContext Context)
{
	// Cleanup Event and Conditions to prevent BP compilation issues
	for (int32 EventIndex = Conditions.Num() - 1; EventIndex >= 0; --EventIndex)
	{
		UMVVMBlueprintViewCondition* Condition = Conditions[EventIndex];
		if (Condition == nullptr)
		{
			Conditions.RemoveAt(EventIndex);
		}
	}

	for (int32 ConditionIndex = Events.Num() - 1; ConditionIndex >= 0; --ConditionIndex)
	{
		UMVVMBlueprintViewEvent* Event = Events[ConditionIndex];
		if (Event == nullptr)
		{
			Events.RemoveAt(ConditionIndex);
		}
	}

	UWidgetBlueprint* WidgetBlueprint = GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint();
	for (FMVVMBlueprintViewBinding& Binding : Bindings)
	{
		Binding.Conversion.SavePinValues(WidgetBlueprint);
	}
	for (UMVVMBlueprintViewEvent* Event : Events)
	{
		Event->SavePinValues();
	}

	Super::PreSave(Context);
}

void UMVVMBlueprintView::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.Property && PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMVVMBlueprintView, Bindings))
	{
		OnBindingsUpdated.Broadcast();
	}
	if (PropertyChangedEvent.Property && PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMVVMBlueprintView, AvailableViewModels))
	{
		OnViewModelsUpdated.Broadcast();
	}
	if (PropertyChangedEvent.Property && PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMVVMBlueprintView, Events))
	{
		OnEventsUpdated.Broadcast();
	}
}

void UMVVMBlueprintView::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChainEvent)
{
	Super::PostEditChangeChainProperty(PropertyChainEvent);
	if (PropertyChainEvent.PropertyChain.Contains(UMVVMBlueprintView::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMVVMBlueprintView, Bindings))))
	{
		OnBindingsUpdated.Broadcast();
	}
	if (PropertyChainEvent.PropertyChain.Contains(UMVVMBlueprintView::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMVVMBlueprintView, AvailableViewModels))))
	{
		OnViewModelsUpdated.Broadcast();
	}
	if (PropertyChainEvent.PropertyChain.Contains(UMVVMBlueprintView::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMVVMBlueprintView, Events))))
	{
		OnEventsUpdated.Broadcast();
	}
}

void UMVVMBlueprintView::PostEditUndo()
{
	Super::PostEditUndo();

	OnBindingsUpdated.Broadcast();
	OnViewModelsUpdated.Broadcast();
	OnEventsUpdated.Broadcast();
	OnConditionsUpdated.Broadcast();
}

void UMVVMBlueprintView::AddAssetTags(FAssetRegistryTagsContext Context) const
{

}

void UMVVMBlueprintView::OnFieldRenamed(UClass* FieldOwnerClass, FName OldObjectName, FName NewObjectName)
{
	bool bRenamed = false;

	UWidgetBlueprint* WidgetBlueprint = GetOuterUMVVMWidgetBlueprintExtension_View()->GetWidgetBlueprint();

	// Rename a copy so Modify() can record the original paths before they change. Only call Modify() when a path
	// contains the renamed field, since this is also invoked on every widget blueprint that references the renamed class.
	auto UpdatePaths = [this, WidgetBlueprint, FieldOwnerClass, &bRenamed, OldObjectName, NewObjectName](FMVVMBlueprintPropertyPath& PropertyPath) -> bool
	{
		FMVVMBlueprintPropertyPath RenamedPath = PropertyPath;
		const bool bDidPathContainField = RenamedPath.OnFieldRenamed(WidgetBlueprint, FieldOwnerClass, OldObjectName, NewObjectName);
		if (bDidPathContainField && !bRenamed)
		{
			Modify();
		}
		bRenamed |= bDidPathContainField;
		PropertyPath = MoveTemp(RenamedPath);
		return bDidPathContainField;
	};

	UE::MVVM::Private::ForEachPropertyPath_Update(this, UpdatePaths, true);

	// Same as FBlueprintEditorUtils::RenameVariableReferences, the conversion graphs are transient and not in GetAllGraphs.
	auto RenameInWrapperGraph = [WidgetBlueprint, FieldOwnerClass, &bRenamed, OldObjectName, NewObjectName](const UMVVMBlueprintViewConversionFunction* ConversionFunction)
	{
		if (UEdGraph* WrapperGraph = ConversionFunction ? ConversionFunction->GetWrapperGraph() : nullptr)
		{
			for (UEdGraphNode* GraphNode : WrapperGraph->Nodes)
			{
				// HandleVariableRenamed only renames references to FieldOwnerClass. Call nodes resolve renamed functions by guid.
				if (UK2Node_Variable* VariableNode = Cast<UK2Node_Variable>(GraphNode))
				{
					const FName PreviousName = VariableNode->GetVarName();
					VariableNode->HandleVariableRenamed(WidgetBlueprint, FieldOwnerClass, WrapperGraph, OldObjectName, NewObjectName);
					bRenamed |= VariableNode->GetVarName() != PreviousName;
				}
			}
		}
	};
	for (const FMVVMBlueprintViewBinding& Binding : GetBindings())
	{
		RenameInWrapperGraph(Binding.Conversion.SourceToDestinationConversion);
		RenameInWrapperGraph(Binding.Conversion.DestinationToSourceConversion);
	}

	if (bRenamed)
	{
		OnBindingsUpdated.Broadcast();
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);
	}
}
#endif

