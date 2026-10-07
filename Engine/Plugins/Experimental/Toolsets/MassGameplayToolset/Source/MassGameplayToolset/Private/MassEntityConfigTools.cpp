// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityConfigTools.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Mass/Debugger.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityTemplateRegistry.h"
#include "MassEntityTraitBase.h"
#include "MassTraitRepository.h"
#include "Misc/ScopeExit.h"
#include "ScopedTransaction.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassEntityConfigTools)

#define LOCTEXT_NAMESPACE "MassGameplayToolset"

namespace UE::Mass::Toolset::Private
{
	bool ValidateConfigOrRaise(const UMassEntityConfigAsset* Config, const TCHAR* FunctionName)
	{
		if (Config != nullptr)
		{
			return true;
		}

		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s: Config is null. Pass a valid UMassEntityConfigAsset."), FunctionName));
		return false;
	}

	bool ValidateTraitClassOrRaise(const UClass* TraitClass, const TCHAR* FunctionName)
	{
		if (TraitClass == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s: TraitClass is null. Pass a concrete UMassEntityTraitBase subclass."), FunctionName));
			return false;
		}

		if (TraitClass->HasAnyClassFlags(CLASS_Abstract))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s: TraitClass '%s' is abstract. Pass a concrete UMassEntityTraitBase subclass."),
				FunctionName, *TraitClass->GetName()));
			return false;
		}

		return true;
	}

	bool ValidateNoPieSessionOrRaise(const TCHAR* FunctionName)
	{
		if (!GEditor || !GEditor->IsPlayingSessionInEditor())
		{
			return true;
		}

		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s: not supported while a PIE session is active."), FunctionName));
		return false;
	}
}

TArray<UMassEntityTraitBase*> UMassEntityConfigTools::GetTraits(UMassEntityConfigAsset* Config)
{
	using namespace UE::Mass::Toolset::Private;

	TArray<UMassEntityTraitBase*> Result;
	if (!ValidateConfigOrRaise(Config, TEXT("GetTraits")))
	{
		return Result;
	}

	CA_ASSUME(Config); // Config null-checked by ValidateConfigOrRaise above
	const TConstArrayView<UMassEntityTraitBase*> Traits = Config->GetConfig().GetTraits();
	Result.Append(Traits);
	return Result;
}

TArray<FMassConfigTraitRef> UMassEntityConfigTools::GetCombinedTraits(UMassEntityConfigAsset* Config)
{
	using namespace UE::Mass::Toolset::Private;

	TArray<FMassConfigTraitRef> Result;
	if (!ValidateConfigOrRaise(Config, TEXT("GetCombinedTraits")))
	{
		return Result;
	}

	CA_ASSUME(Config); // Config null-checked by ValidateConfigOrRaise above
	const TArray<FMassEditableTraitInstance> EditableTraits = Config->GetConfig().GetCombinedEditableTraits();
	Result.Reserve(EditableTraits.Num());
	for (const FMassEditableTraitInstance& Editable : EditableTraits)
	{
		FMassConfigTraitRef Ref;
		Ref.Trait = Editable.Trait;
		Ref.OwningConfig = Editable.OwningConfigAsset;
		Result.Add(Ref);
	}
	return Result;
}

UMassEntityTraitBase* UMassEntityConfigTools::AddTrait(UMassEntityConfigAsset* Config, TSubclassOf<UMassEntityTraitBase> TraitClass)
{
	using namespace UE::Mass::Toolset::Private;

	if (!ValidateConfigOrRaise(Config, TEXT("AddTrait")) || !ValidateTraitClassOrRaise(TraitClass, TEXT("AddTrait"))
		|| !ValidateNoPieSessionOrRaise(TEXT("AddTrait")))
	{
		return nullptr;
	}

	CA_ASSUME(Config); // Config null-checked by ValidateConfigOrRaise above
	return Config->AddTrait(TraitClass);
}

bool UMassEntityConfigTools::RemoveTrait(UMassEntityConfigAsset* Config, TSubclassOf<UMassEntityTraitBase> TraitClass)
{
	using namespace UE::Mass::Toolset::Private;

	if (!ValidateConfigOrRaise(Config, TEXT("RemoveTrait")) || !ValidateTraitClassOrRaise(TraitClass, TEXT("RemoveTrait"))
		|| !ValidateNoPieSessionOrRaise(TEXT("RemoveTrait")))
	{
		return false;
	}

	CA_ASSUME(Config); // Config null-checked by ValidateConfigOrRaise above
	return Config->RemoveTrait(TraitClass);
}

void UMassEntityConfigTools::SetParentConfig(UMassEntityConfigAsset* Config, UMassEntityConfigAsset* Parent)
{
	using namespace UE::Mass::Toolset::Private;

	if (!ValidateConfigOrRaise(Config, TEXT("SetParentConfig")) || !ValidateNoPieSessionOrRaise(TEXT("SetParentConfig")))
	{
		return;
	}

	if (Parent == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("SetParentConfig: Parent is null. Clearing a parent config is not supported."));
		return;
	}

	// Reject a parent whose own ancestry already reaches Config (or is Config itself) - that cycles.
	for (const UMassEntityConfigAsset* Ancestor = Parent; Ancestor != nullptr; Ancestor = Ancestor->GetConfig().GetParent())
	{
		if (Ancestor == Config)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("SetParentConfig: assigning '%s' as parent of '%s' would form a cycle."),
				*Parent->GetName(), *Config->GetName()));
			return;
		}
	}

	const FScopedTransaction Transaction(LOCTEXT("SetParentConfig", "Set Mass entity config parent"));
	Config->Modify();
	Config->GetMutableConfig().SetParentAsset(*Parent);
}

TArray<FString> UMassEntityConfigTools::ValidateConfig(UMassEntityConfigAsset* Config)
{
	using namespace UE::Mass::Toolset::Private;

	TArray<FString> Problems;
	if (!ValidateConfigOrRaise(Config, TEXT("ValidateConfig")))
	{
		return Problems;
	}

	UWorld* const EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (EditorWorld == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("ValidateConfig: no editor world is available to build the template in."));
		return Problems;
	}

#if WITH_MASSENTITY_DEBUG && WITH_EDITORONLY_DATA
	// Mass reports per-trait validation detail through FMassDebugger::OnDebugEvent - the same channel
	// the entity-config editor's message log consumes. Subscribing for the duration of the build lets
	// us return structured problems, including trait-specific ValidateTemplate failures that never
	// reach the text log. The events fire synchronously on this (game) thread during the build.
	FDelegateHandle EventHandle = FMassDebugger::OnDebugEvent.AddLambda(
		[&Problems](const FName EventName, FConstStructView Payload, EMassDebugMessageSeverity)
		{
			// OnDebugEvent is a thread-safe multicast point. Our build runs synchronously on the game
			// thread, so ignore any unrelated off-thread broadcast - that keeps the by-reference capture
			// of Problems single-threaded and race-free.
			if (!IsInGameThread())
			{
				return;
			}

			if (const FMassMissingTraitMessage* Missing = Payload.GetPtr<const FMassMissingTraitMessage>())
			{
				FString Line = FString::Printf(TEXT("%s: missing required element %s"),
					*GetNameSafe(Missing->RequestingTrait), *GetNameSafe(Missing->MissingType));
				if (Missing->RemovedByTrait != nullptr)
				{
					Line += FString::Printf(TEXT(" (removed by %s)"), *GetNameSafe(Missing->RemovedByTrait));
				}
				else if (Missing->MissingType != nullptr)
				{
					const TConstArrayView<FName> Providers =
						UE::Mass::Editor::GetTraitsNameAddingElements(Missing->MissingType->GetFName());
					if (Providers.Num() > 0)
					{
						TArray<FString> ProviderNames;
						ProviderNames.Reserve(Providers.Num());
						for (const FName Provider : Providers)
						{
							ProviderNames.Add(Provider.ToString());
						}
						Line += FString::Printf(TEXT(" - provided by: %s"), *FString::Join(ProviderNames, TEXT(", ")));
					}
				}
				Problems.Add(MoveTemp(Line));
			}
			else if (const FMassDuplicateElementsMessage* Duplicate = Payload.GetPtr<const FMassDuplicateElementsMessage>())
			{
				Problems.Add(FString::Printf(TEXT("%s: element %s already added by %s"),
					*GetNameSafe(Duplicate->DuplicatingTrait), *GetNameSafe(Duplicate->Element),
					*GetNameSafe(Duplicate->OriginalTrait)));
			}
			else if (const FMassGenericDebugEvent* Generic = Payload.GetPtr<const FMassGenericDebugEvent>())
			{
				if (EventName == UE::Mass::Debug::TraitFailedValidation)
				{
					Problems.Add(FString::Printf(TEXT("%s: trait-specific validation failed"),
						*GetNameSafe(Generic->Context)));
				}
			}
		});
	ON_SCOPE_EXIT { FMassDebugger::OnDebugEvent.Remove(EventHandle); };

	const bool bValid = Config->GetMutableConfig().ValidateEntityTemplate(*EditorWorld);
#else
	const bool bValid = Config->GetMutableConfig().ValidateEntityTemplate(*EditorWorld);
#endif // WITH_MASSENTITY_DEBUG && WITH_EDITORONLY_DATA

	// bValid is authoritative. If the build failed but emitted no structured detail (e.g. the debug
	// channel is compiled out), fall back to a generic message rather than reporting a clean result.
	if (!bValid && Problems.IsEmpty())
	{
		Problems.Add(TEXT("Entity template validation failed; see the Mass log for details."));
	}
	return Problems;
}

#undef LOCTEXT_NAMESPACE
