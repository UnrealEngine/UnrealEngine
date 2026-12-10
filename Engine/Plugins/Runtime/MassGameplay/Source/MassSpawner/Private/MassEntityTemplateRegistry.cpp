// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityTemplateRegistry.h"
#include "MassSpawnerValidationUtils.h"
#include "MassWorldUtils.h"
#include "MassCommonTypes.h"
#include "MassSpawnerTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/ModuleElementLedger.h"
#include "Engine/World.h"
#include "VisualLogger/VisualLogger.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "MassEntityTraitBase.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Mass/Debugger.h"
#include "MassEntityEditor.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassEntityTemplateRegistry)

#define LOCTEXT_NAMESPACE "Mass"

namespace UE::Mass::Debug
{
	const FName TraitFailedValidation(TEXT("TraitFailedValidation"));
	const FName TraitIgnored(TEXT("TraitIgnored"));
	const FName TraitOverridden(TEXT("TraitOverridden"));

	static bool bReportDuplicatedFragmentsAsWarnings = false;
	// anonymous namespace to force CVars's uniqueness - we use the same name in many places, sometimes withing same namespaces
	namespace 
	{
		FAutoConsoleVariableRef CVars[] =
		{
			{ TEXT("mass.template.DuplicateElementsAsWarnings")
				, bReportDuplicatedFragmentsAsWarnings
				, TEXT("Whether to report a detection of a given element type being added by multiple traits as a Warning. Otherise we print the information out as `Info`")
				, ECVF_Cheat}
		};
	}
}

//----------------------------------------------------------------------//
// FMassEntityTemplateRegistry 
//----------------------------------------------------------------------//
TMap<const UScriptStruct*, FMassEntityTemplateRegistry::FStructToTemplateBuilderDelegate> FMassEntityTemplateRegistry::StructBasedBuilders;

FMassEntityTemplateRegistry::FMassEntityTemplateRegistry(UObject* InOwner)
	: Owner(InOwner)
{
}

FMassEntityTemplateRegistry::~FMassEntityTemplateRegistry()
{
	UE::Mass::ModuleElementLedger::UnregisterUnloadParticipant(UnloadParticipantHandle);
}

void FMassEntityTemplateRegistry::RegisterUnloadParticipant()
{
	// same check-then-register idiom as UMassObserverRegistry::RegisterUnloadParticipant, without the lock
	checkf(IsInGameThread(), TEXT("the registry, its template map and this registration latch are game-thread-owned"));
	if (UE::Mass::ModuleElementLedger::IsParticipantRegistrationCurrent(UnloadParticipantHandle))
	{
		return;
	}
	if (UE::Mass::ModuleElementLedger::IsRetiredAtExit())
	{
		return;
	}
	UnloadParticipantHandle.Reset();

	// Never parked: a dropped entry's solely-owned InitialFragmentValues must destruct while the dying types are valid.
	// Mid-phase application is safe: every template-map reader is game-thread code like the broadcast, so the drop
	// is ordered with the readers rather than concurrent, and it destroys only template-owned data.
	const auto ApplyDuringBroadcast = [this](const UE::Mass::FModuleUnloadContext& Context, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
	{
		DropTemplatesOfUnloadingTypes(Context);
		return UE::Mass::EModuleUnloadDisposition::Applied;
	};
	const auto NoParkedWorkDeadline = [](UE::Mass::EModuleUnloadDeadline) {};
	UnloadParticipantHandle = UE::Mass::ModuleElementLedger::RegisterManifestUnloadParticipant(
		ApplyDuringBroadcast, NoParkedWorkDeadline, TEXT("MassEntityTemplateRegistry"));
}

void FMassEntityTemplateRegistry::DropTemplatesOfUnloadingTypes(const UE::Mass::FModuleUnloadContext& Context)
{
	if (TemplateIDToTemplateMap.IsEmpty())
	{
		return;
	}

	if (Context.bAffectedSetsComplete == false)
	{
		// a package the ledger never saw registering contributes no affected set; IsAffected's package-name
		// fallback carries that path
		UE_LOGF(LogMass, Log, "ModuleUnload: affected sets incomplete; matching entity templates against the tracker's types");
	}

	const FMassElementBitSet DyingElements = UE::Mass::GatherUnloadingElementTypes(Context);
	// a type the tracker never saw cannot be in any composition
	if (DyingElements.IsEmpty())
	{
		return;
	}

	for (TMap<FMassEntityTemplateID, TSharedRef<FMassEntityTemplate>>::TIterator It = TemplateIDToTemplateMap.CreateIterator(); It; ++It)
	{
		if (It->Value->GetCompositionDescriptor().GetElementsBitSet().HasAny(DyingElements))
		{
			UE_LOGF(LogMass, Log, "ModuleUnload: dropped entity template %ls (%ls) - its composition carries unloading element types"
				, *It->Value->GetTemplateName(), *It->Key.ToString());
			It.RemoveCurrent();
		}
	}
}

void FMassEntityTemplateRegistry::ShutDown()
{
	TemplateIDToTemplateMap.Reset();
	EntityManager = nullptr;
	UE::Mass::ModuleElementLedger::UnregisterUnloadParticipant(UnloadParticipantHandle);
}

UWorld* FMassEntityTemplateRegistry::GetWorld() const 
{
	return Owner.IsValid() ? Owner->GetWorld() : nullptr;
}

FMassEntityTemplateRegistry::FStructToTemplateBuilderDelegate& FMassEntityTemplateRegistry::FindOrAdd(const UScriptStruct& DataType)
{
	return StructBasedBuilders.FindOrAdd(&DataType);
}

void FMassEntityTemplateRegistry::Initialize(const TSharedPtr<FMassEntityManager>& InEntityManager)
{
	if (EntityManager)
	{
		ensureMsgf(EntityManager == InEntityManager, TEXT("Attempting to store a different EntityManager then the previously stored one - this indicated a set up issue, attempting to use multiple EntityManager instances"));
		return;
	}

	EntityManager = InEntityManager;
	RegisterUnloadParticipant();
}

void FMassEntityTemplateRegistry::DebugReset()
{
#if WITH_MASSGAMEPLAY_DEBUG
	TemplateIDToTemplateMap.Reset();
#endif // WITH_MASSGAMEPLAY_DEBUG
}

const TSharedRef<FMassEntityTemplate>* FMassEntityTemplateRegistry::FindTemplateFromTemplateID(FMassEntityTemplateID TemplateID) const
{
	return TemplateIDToTemplateMap.Find(TemplateID);
}

const TSharedRef<FMassEntityTemplate>& FMassEntityTemplateRegistry::FindOrAddTemplate(FMassEntityTemplateID TemplateID, FMassEntityTemplateData&& TemplateData)
{
	check(EntityManager);
	const TSharedRef<FMassEntityTemplate>* ExistingTemplate = FindTemplateFromTemplateID(TemplateID);
	if (ExistingTemplate != nullptr)
	{
		return *ExistingTemplate;
	}

	// ledger retirement redraws its generation, so after a revival Initialize's handle is stale; re-registering
	// before an insertion covers the whole map again, not just the new entry
	RegisterUnloadParticipant();
	return TemplateIDToTemplateMap.Add(TemplateID, FMassEntityTemplate::MakeFinalTemplate(*EntityManager, MoveTemp(TemplateData), TemplateID));
}

void FMassEntityTemplateRegistry::DestroyTemplate(FMassEntityTemplateID TemplateID)
{
	TemplateIDToTemplateMap.Remove(TemplateID);
}

//----------------------------------------------------------------------//
// FMassEntityTemplateBuildContext 
//----------------------------------------------------------------------//
FMassEntityTemplateBuildContext::FMassEntityTemplateBuildContext(FMassEntityTemplateData& InTemplate, FMassEntityTemplateID InTemplateID)
	: TargetNetMode(NM_Standalone)
	, TemplateData(InTemplate)
	, TemplateID(InTemplateID)
{
}

bool FMassEntityTemplateBuildContext::BuildFromTraits(TConstArrayView<UMassEntityTraitBase*> Traits, const UWorld& World
	, const EProcessorExecutionFlags ExecutionFlagsOverride, FValidationCounts* OutValidationCounts)
{
	ensureMsgf(bBuildInProgress == false, TEXT("Unexpected occurrence - it suggests FMassEntityTemplateBuildContext::BuildFromTraits "
		"has been called as a consequence of some UMassEntityTraitBase::BuildTemplate call. Check the callstack."));

	// the filter mask decides which traits take part; the net mode and execution flags traits read come from the override
	// when one is given, otherwise from the build world
	EProcessorExecutionFlags TraitFilterFlags = EProcessorExecutionFlags::None;
	ValidationTargetFlags = EProcessorExecutionFlags::None;
	if (ExecutionFlagsOverride != EProcessorExecutionFlags::None)
	{
		TraitFilterFlags = ExecutionFlagsOverride;
		TargetExecutionFlags = ExecutionFlagsOverride;
		TargetNetMode = UE::Mass::Utils::GetNetModeForExecutionFlags(ExecutionFlagsOverride);
		if (BuildPurpose == EMassTemplateBuildPurpose::Validation)
		{
			ValidationTargetFlags = ExecutionFlagsOverride;
		}
	}
	else
	{
		TargetExecutionFlags = UE::Mass::Utils::DetermineProcessorExecutionFlags(&World);
		TraitFilterFlags = World.IsGameWorld() ? TargetExecutionFlags : EProcessorExecutionFlags::All;
		TargetNetMode = World.GetNetMode();
	}

	if (BuildPurpose == EMassTemplateBuildPurpose::Validation)
	{
		UE_LOGF(LogMass, Log, "%ls: validating entity template for %ls", *TemplateData.GetTemplateName()
			, ValidationTargetFlags != EProcessorExecutionFlags::None
				? *UE::Mass::Utils::GetExecutionTargetDisplayName(ValidationTargetFlags).ToString()
				: TEXT("every trait"));
	}

	bBuildInProgress = true;
	for (const UMassEntityTraitBase* Trait : Traits)
	{
		check(Trait);
		if (static_cast<bool>(Trait->ValidTargetConfig & TraitFilterFlags)
			&& SetTraitBeingProcessed(Trait))
		{
			Trait->BuildTemplate(*this, World);
		}
	}
	// now remove all that has been requested to be removed
	// those are only tags for now, thus the shortcut of going directly for tags
	for (FRemovedType& Removed : RemovedTypes)
	{
		check(Removed.TypeRemoved);
		TemplateData.RemoveTag(CastChecked<UScriptStruct>(Removed.TypeRemoved));
	}

	bBuildInProgress = false;

	FValidationCounts Counts;
	const bool bTemplateValid = ValidateBuildContext(World, Counts);
	if (OutValidationCounts)
	{
		*OutValidationCounts = Counts;
	}

	ResetBuildTimeData();

	return bTemplateValid;
}

void FMassEntityTemplateBuildContext::AddConstSharedFragment(const FConstSharedStruct& InSharedFragment)
{
	const UScriptStruct* FragmentType = InSharedFragment.GetScriptStruct();
	checkf(FragmentType, TEXT("Expecting a valid shared fragment type"));
	TypeAdded(FragmentType);

	const FConstSharedStruct* ExistingValue = nullptr;
	if (TemplateData.GetCompositionDescriptor().GetElementsBitSet().Contains(FragmentType))
	{
		ExistingValue = TemplateData.GetSharedFragmentValues().GetConstSharedFragments().FindByPredicate(FStructTypeEqualOperator(InSharedFragment));
		// by contents: operator== is instance identity, and equal values can come from different shared instances
		if (ExistingValue && !ExistingValue->CompareStructValues(InSharedFragment))
		{
			ReportConflictingSharedFragment(FragmentType, TEXT("const shared fragment"));
		}
	}

	// the first value stays whatever the second holds; the template data itself only accepts the identical instance again
	if (ExistingValue == nullptr)
	{
		TemplateData.AddConstSharedFragment(InSharedFragment);
	}
}

void FMassEntityTemplateBuildContext::AddSharedFragment(const FSharedStruct& InSharedFragment)
{
	const UScriptStruct* FragmentType = InSharedFragment.GetScriptStruct();
	checkf(FragmentType, TEXT("Expecting a valid shared fragment type"));
	TypeAdded(FragmentType);

	const FSharedStruct* ExistingValue = nullptr;
	if (TemplateData.GetCompositionDescriptor().GetElementsBitSet().Contains(FragmentType))
	{
		ExistingValue = TemplateData.GetSharedFragmentValues().GetSharedFragments().FindByPredicate(FStructTypeEqualOperator(InSharedFragment));
		// by instance: mutable shared fragments typically hold unreflected runtime state (e.g. a TMassLODCalculator) that
		// CompareStructValues cannot see, and GetOrCreateSharedFragment already returns one instance per hashed value
		if (ExistingValue && *ExistingValue != InSharedFragment)
		{
			ReportConflictingSharedFragment(FragmentType, TEXT("shared fragment"));
		}
	}

	// the first instance is kept; the template data ensures on any other instance of the type
	if (ExistingValue == nullptr)
	{
		TemplateData.AddSharedFragment(InSharedFragment);
	}
}

void FMassEntityTemplateBuildContext::ReportConflictingSharedFragment(const UScriptStruct* FragmentType, const TCHAR* FragmentKind)
{
	const UMassEntityTraitBase* ConflictingTrait = TraitsData.Last().Trait;
	// the earliest trait that added the type; the conflicting trait itself when it added both values
	const FTraitData* OriginalData = TraitsData.FindByPredicate([FragmentType](const FTraitData& Data)
		{
			return Data.TypesAdded.Contains(FragmentType);
		});
	const UMassEntityTraitBase* OriginalTrait = OriginalData ? OriginalData->Trait : nullptr;

	UE_LOGF(LogMass, Error, "%ls%ls: %ls %ls already added by %ls with a different value; keeping the first value."
		, *GetTargetLogPrefix(), *GetNameSafe(ConflictingTrait), FragmentKind, *GetNameSafe(FragmentType), *GetNameSafe(OriginalTrait));
	ConflictingSharedFragments.Add({FragmentType, OriginalTrait, ConflictingTrait});
}

FString FMassEntityTemplateBuildContext::GetTargetLogPrefix() const
{
	return ValidationTargetFlags != EProcessorExecutionFlags::None
		? FString::Printf(TEXT("[%s] "), *UE::Mass::Utils::GetExecutionTargetDisplayName(ValidationTargetFlags).ToString())
		: FString();
}

bool FMassEntityTemplateBuildContext::SetTraitBeingProcessed(const UMassEntityTraitBase* Trait)
{
	bool bAlreadyProcessed = false;
	if (Trait != nullptr)
	{
		TraitsProcessed.Add(Trait, &bAlreadyProcessed);
	}

	if (bAlreadyProcessed == false)
	{
		TraitsData.Add({Trait});
		return true;
	}

	UE_LOGF(LogMass, Warning, "Attempting to add %ls to FMassEntityTemplateBuildContext while this trait instance has already been added."
		, *GetNameSafe(Trait));

	IgnoredTraits.Add(Trait);
	return false;
}

bool FMassEntityTemplateBuildContext::ValidateBuildContext(const UWorld& World, FValidationCounts& OutCounts)
{
#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR && WITH_EDITORONLY_DATA && WITH_MASSENTITY_DEBUG
#define IF_MESSAGES(Message) if (GEditor) { Message }
#else
#define IF_MESSAGES(_)
#endif

	OutCounts = FValidationCounts();
	int32& ErrorCount = OutCounts.Errors;
	int32& WarningCount = OutCounts.Warnings;
	int32& InfosCount = OutCounts.Infos;

	// ValidationTargetFlags stamps the events: the target of a per-target validation run, None for every other build
	const FString LogPrefix = GetTargetLogPrefix();

	// Doing the trait-specific validation first since it can add required elements to the build context
	for (FTraitData& TraitData : TraitsData)
	{
		UMassEntityTraitBase::FAdditionalTraitRequirements TraitRequirementsWrapper(TraitData.TypesRequired);
		if (LIKELY(TraitData.Trait) && TraitData.Trait->ValidateTemplate(*this, World, TraitRequirementsWrapper) == false)
		{
			++ErrorCount;
			IF_MESSAGES(
				FMassDebugger::DebugEvent(UE::Mass::Debug::TraitFailedValidation
					, FConstStructView::Make(FMassTraitValidationFailedMessage(TraitData.Trait, ValidationTargetFlags)));
			);
		}
	}

	TMap<const UStruct*, const UMassEntityTraitBase*> TypesAlreadyAdded;

	// these are non-critical warnings, we want to report these to the users as a potential configuration issue,
	// but it won't affect the final entity template composition (for example adding the same fragment is fine since 
	// the entity template handles that gracefully).
	for (const FTraitData& TraitData : TraitsData)
	{
		for (const UStruct* TypeAdded : TraitData.TypesAdded)
		{
			const UMassEntityTraitBase*& SourceTrait = TypesAlreadyAdded.FindOrAdd(TypeAdded);
			if (SourceTrait != nullptr)
			{
				if (UE::Mass::Debug::bReportDuplicatedFragmentsAsWarnings)
				{
					// we report this only if it wasn't added twice by the same trait, the one we're processing right now
					UE_CLOGF(SourceTrait != TraitData.Trait
						, LogMass, Warning, "%ls%ls: Fragment %ls already added by %ls. Check the entity config for conflicting traits"
						, *LogPrefix, *GetNameSafe(TraitData.Trait), *GetNameSafe(TypeAdded), *SourceTrait->GetName());
					++WarningCount;
				}
				IF_MESSAGES(
					FMassDebugger::DebugEvent(FMassDuplicateElementsMessage::StaticStruct()->GetFName()
						, FConstStructView::Make(FMassDuplicateElementsMessage{TraitData.Trait, SourceTrait, TypeAdded, ValidationTargetFlags})
						, UE::Mass::Debug::bReportDuplicatedFragmentsAsWarnings ? EMassDebugMessageSeverity::Warning : EMassDebugMessageSeverity::Info);
				);
			}
			else
			{
				SourceTrait = TraitData.Trait;
			}
		}
	}

	// now to properly test if something required was removed we need to filter TypesAlreadyAdded first
	for (const FRemovedType& RemovedElement : RemovedTypes)
	{
		if (RemovedElement.TypeRemoved)
		{
			TypesAlreadyAdded.Remove(RemovedElement.TypeRemoved);
		}
	}

	// these are critical, we're going to fail the validation if anything here fails
	for (const FTraitData& TraitData : TraitsData)
	{
		for (const UStruct* TypeRequired : TraitData.TypesRequired)
		{
			if (TypesAlreadyAdded.Contains(TypeRequired) == false)
			{
				UE_LOGF(LogMass, Error, "%ls%ls: Missing required element of type %ls"
					, *LogPrefix, *GetNameSafe(TraitData.Trait), *GetNameSafe(TypeRequired));
				++ErrorCount;
				IF_MESSAGES(
				{
					// check if it was removed
					const UMassEntityTraitBase* RemovedByTrait = nullptr;
					const int32 RemoverIndex = RemovedTypes.Find(FRemovedType({TypeRequired}));
					if (RemoverIndex != INDEX_NONE)
					{
						RemovedByTrait = RemovedTypes[RemoverIndex].Remover;
					}

					FMassDebugger::DebugEvent<FMassMissingTraitMessage>(TraitData.Trait, TypeRequired, RemovedByTrait, ValidationTargetFlags);
				});
			}
		}
	}

	// already logged by the Add*SharedFragment call, which has the call-site context; here they fail the validation
	for (const FConflictingSharedFragment& Conflict : ConflictingSharedFragments)
	{
		++ErrorCount;
		IF_MESSAGES(
			FMassDebugger::DebugEvent(FMassConflictingSharedFragmentMessage::StaticStruct()->GetFName()
				, FConstStructView::Make(FMassConflictingSharedFragmentMessage{Conflict.OriginalTrait, Conflict.ConflictingTrait
					, Conflict.Type, ValidationTargetFlags})
				, EMassDebugMessageSeverity::Error);
		);
	}

	for (const UMassEntityTraitBase* IgnoredTrait : IgnoredTraits)
	{
		IF_MESSAGES(
			FMassDebugger::DebugEvent(UE::Mass::Debug::TraitIgnored, FConstStructView::Make(FMassGenericDebugEvent{IgnoredTrait}));
		);
		++WarningCount;
	}

	for (const UMassEntityTraitBase* Trait : OverriddenTraits)
	{
		UE::Mass::Spawner::Private::ReportOverriddenTrait(Trait);
		++InfosCount;
	}
	
	// @todo add dependencies on trait classes? might be hard if traits are unrelated, like requiring UMassLODCollectorTrait 
	// or UMassDistanceLODCollectorTrait - both supply alternative implementations of a given functionality, but are unrelated.
	// Could be done with a complex requirements system (similar to entity queries - "all of X", "any of Y", etc) - probably 
	// not worth it since we don't even have a use case for it right now.

#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR
	// a Validation build is one of several runs; FMassEntityConfig::ValidateEntityTemplate shows their aggregate
	if (BuildPurpose != EMassTemplateBuildPurpose::Validation && (ErrorCount || WarningCount || InfosCount))
	{
		UE::Mass::Spawner::Private::ShowValidationNotification(
			FText::FormatOrdered(LOCTEXT("TraitResult", "Mass Entity Template validation:\n{0} errors and {1} warnings found. {2} notes.")
				, ErrorCount, WarningCount, InfosCount)
			, ErrorCount > 0);
	}
#endif // WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR

#undef IF_MESSAGES

	// only the Errors render the template invalid, Warnings just warn about stuff not being set up quite right, but we can recover.
	return (ErrorCount == 0);
}

//----------------------------------------------------------------------//
// UE::Mass::Spawner::Private
//----------------------------------------------------------------------//
namespace UE::Mass::Spawner::Private
{
	void ReportOverriddenTrait(const TNotNull<const UMassEntityTraitBase*> Trait)
	{
#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR && WITH_EDITORONLY_DATA && WITH_MASSENTITY_DEBUG
		if (GEditor)
		{
			FMassDebugger::DebugEvent(UE::Mass::Debug::TraitOverridden, FConstStructView::Make(FMassGenericDebugEvent{Trait}));
		}
#endif // WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR && WITH_EDITORONLY_DATA && WITH_MASSENTITY_DEBUG
	}

#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR
	void ShowValidationNotification(const FText& Message, const bool bHasErrors)
	{
		if (GEditor)
		{
			FMassEditorNotification Notification;
			Notification.Message = Message;
			Notification.Severity = bHasErrors ? EMessageSeverity::Error : EMessageSeverity::Warning;
			Notification.bIncludeSeeOutputLogForDetails = true;
			Notification.Show();
		}
	}
#endif // WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR
} // namespace UE::Mass::Spawner::Private

#undef LOCTEXT_NAMESPACE 
