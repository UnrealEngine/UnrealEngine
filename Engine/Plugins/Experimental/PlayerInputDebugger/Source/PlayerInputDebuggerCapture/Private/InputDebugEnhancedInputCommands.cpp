// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputDebugEnhancedInputCommands.h"

#include "EnhancedInputSubsystemInterface.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "GameplayTagContainer.h"
#include "GameplayTagsManager.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputMappingQuery.h"
#include "InputModifiers.h"
#include "InputTriggers.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UserSettings/EnhancedInputUserSettings.h"

namespace UE::PlayerInputDebugger
{

namespace Private
{
	static_assert(static_cast<uint8>(EInputDebugMappingRebuildType::None) == static_cast<uint8>(EInputMappingRebuildType::None)
		&& static_cast<uint8>(EInputDebugMappingRebuildType::Rebuild) == static_cast<uint8>(EInputMappingRebuildType::Rebuild)
		&& static_cast<uint8>(EInputDebugMappingRebuildType::RebuildWithFlush) == static_cast<uint8>(EInputMappingRebuildType::RebuildWithFlush),
		"EInputDebugMappingRebuildType must mirror EInputMappingRebuildType");

	static_assert(EMappingQueryIssueFlags::ReservedByAction == static_cast<int32>(EMappingQueryIssue::ReservedByAction)
		&& EMappingQueryIssueFlags::HidesExistingMapping == static_cast<int32>(EMappingQueryIssue::HidesExistingMapping)
		&& EMappingQueryIssueFlags::HiddenByExistingMapping == static_cast<int32>(EMappingQueryIssue::HiddenByExistingMapping)
		&& EMappingQueryIssueFlags::CollisionWithMappingInSameContext == static_cast<int32>(EMappingQueryIssue::CollisionWithMappingInSameContext)
		&& EMappingQueryIssueFlags::ForcesTypePromotion == static_cast<int32>(EMappingQueryIssue::ForcesTypePromotion)
		&& EMappingQueryIssueFlags::ForcesTypeDemotion == static_cast<int32>(EMappingQueryIssue::ForcesTypeDemotion)
		&& EMappingQueryIssueFlags::StandardFatal == static_cast<int32>(DefaultMappingIssues::StandardFatal),
		"EMappingQueryIssueFlags must mirror EMappingQueryIssue");

	/** Everything a single operation needs, so the per-operation code only reads fields and reports errors. */
	struct FCommandContext
	{
		const FPlayerInputDebuggerEnhancedInputCommandRequest& Request;
		FPlayerInputDebuggerEnhancedInputCommandResponse& Response;
		UEnhancedInputLocalPlayerSubsystem& Subsystem;

		/** Records the failure and returns false, so callers can `return Fail(...)`. */
		bool Fail(FString Error)
		{
			Response.bSuccess = false;
			Response.Error = MoveTemp(Error);
			return false;
		}
	};

	static bool LooksLikePath(const FString& NameOrPath)
	{
		return NameOrPath.Contains(TEXT("/")) || NameOrPath.Contains(TEXT("."));
	}

	/**
	 * Loads an asset by path, or finds an already loaded one by object name.
	 * Names are only matched against loaded objects: a debugger must not pull
	 * arbitrary content into the game, and an unloaded context could not be in
	 * use anyway.
	 */
	template <typename AssetType>
	static AssetType* ResolveAsset(const FString& NameOrPath, const TCHAR* Role, FString& OutError)
	{
		if (NameOrPath.IsEmpty())
		{
			OutError = FString::Printf(TEXT("%s is required (asset path or loaded asset name)."), Role);
			return nullptr;
		}

		if (LooksLikePath(NameOrPath))
		{
			UObject* Object = FSoftObjectPath(NameOrPath).TryLoad();
			if (!Object)
			{
				OutError = FString::Printf(TEXT("%s '%s' could not be loaded."), Role, *NameOrPath);
				return nullptr;
			}
			AssetType* Asset = Cast<AssetType>(Object);
			if (!Asset)
			{
				OutError = FString::Printf(TEXT("%s '%s' is a %s, not a %s."), Role, *NameOrPath, *Object->GetClass()->GetName(), *AssetType::StaticClass()->GetName());
			}
			return Asset;
		}

		TArray<AssetType*> Matches;
		for (TObjectIterator<AssetType> It(RF_ClassDefaultObject | RF_ArchetypeObject); It; ++It)
		{
			if (It->GetName().Equals(NameOrPath, ESearchCase::IgnoreCase))
			{
				Matches.Add(*It);
			}
		}

		if (Matches.IsEmpty())
		{
			OutError = FString::Printf(TEXT("No loaded %s is named '%s'. Pass the asset path to load one."), *AssetType::StaticClass()->GetName(), *NameOrPath);
			return nullptr;
		}
		if (Matches.Num() > 1)
		{
			TArray<FString> Paths;
			for (const AssetType* Match : Matches)
			{
				Paths.Add(Match->GetPathName());
			}
			OutError = FString::Printf(TEXT("'%s' names %d loaded %s objects; pass one of their paths: %s"),
				*NameOrPath, Matches.Num(), *AssetType::StaticClass()->GetName(), *FString::Join(Paths, TEXT(", ")));
			return nullptr;
		}
		return Matches[0];
	}

	static UInputMappingContext* ResolveMappingContext(FCommandContext& Context)
	{
		FString Error;
		UInputMappingContext* MappingContext = ResolveAsset<UInputMappingContext>(Context.Request.MappingContext, TEXT("MappingContext"), Error);
		if (!MappingContext)
		{
			Context.Fail(MoveTemp(Error));
		}
		return MappingContext;
	}

	static UInputAction* ResolveInputAction(FCommandContext& Context)
	{
		FString Error;
		UInputAction* Action = ResolveAsset<UInputAction>(Context.Request.InputAction, TEXT("InputAction"), Error);
		if (!Action)
		{
			Context.Fail(MoveTemp(Error));
		}
		return Action;
	}

	/** The action behind a player mappable key setting, resolved here so a bad name is an error rather than an Enhanced Input warning. */
	static const UInputAction* ResolveMappedAction(FCommandContext& Context)
	{
		if (Context.Request.MappingName.IsNone())
		{
			Context.Fail(TEXT("MappingName is required."));
			return nullptr;
		}

		const UEnhancedInputUserSettings* UserSettings = Context.Subsystem.GetUserSettings();
		if (!UserSettings)
		{
			Context.Fail(TEXT("The player has no Enhanced Input user settings, so player mapping names cannot be resolved. Use the *ForAction operation instead."));
			return nullptr;
		}

		const UInputAction* Action = UserSettings->FindInputActionForMapping(Context.Request.MappingName);
		if (!Action)
		{
			Context.Fail(FString::Printf(TEXT("No player mappable key setting is named '%s'."), *Context.Request.MappingName.ToString()));
		}
		return Action;
	}

	/** Instantiates the requested modifier or trigger classes. Transient objects; a continuous injection's map keeps them alive. */
	template <typename ObjectType>
	static bool InstantiateClasses(FCommandContext& Context, const TArray<FString>& ClassNames, const TCHAR* Role, TArray<ObjectType*>& OutObjects)
	{
		for (const FString& ClassName : ClassNames)
		{
			if (ClassName.IsEmpty())
			{
				continue;
			}

			UClass* Class = LooksLikePath(ClassName)
				? LoadObject<UClass>(nullptr, *ClassName)
				: UClass::TryFindTypeSlow<UClass>(ClassName);
			if (!Class)
			{
				return Context.Fail(FString::Printf(TEXT("%s class '%s' was not found."), Role, *ClassName));
			}
			if (!Class->IsChildOf<ObjectType>() || Class->HasAnyClassFlags(CLASS_Abstract))
			{
				return Context.Fail(FString::Printf(TEXT("'%s' is not a concrete %s class."), *ClassName, *ObjectType::StaticClass()->GetName()));
			}
			OutObjects.Add(NewObject<ObjectType>(GetTransientPackage(), Class));
		}
		return true;
	}

	static bool InstantiateModifiersAndTriggers(FCommandContext& Context, TArray<UInputModifier*>& OutModifiers, TArray<UInputTrigger*>& OutTriggers)
	{
		return InstantiateClasses(Context, Context.Request.ModifierClasses, TEXT("Modifier"), OutModifiers)
			&& InstantiateClasses(Context, Context.Request.TriggerClasses, TEXT("Trigger"), OutTriggers);
	}

	static bool ResolveTags(FCommandContext& Context, FGameplayTagContainer& OutTags)
	{
		for (const FString& TagName : Context.Request.Tags)
		{
			const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(*TagName), /*ErrorIfNotFound*/ false);
			if (!Tag.IsValid())
			{
				return Context.Fail(FString::Printf(TEXT("'%s' is not a registered gameplay tag on this instance."), *TagName));
			}
			OutTags.AddTag(Tag);
		}
		return true;
	}

	static FModifyContextOptions MakeModifyContextOptions(const FPlayerInputDebuggerEnhancedInputCommandRequest& Request)
	{
		FModifyContextOptions Options;
		Options.bIgnoreAllPressedKeysUntilRelease = Request.bIgnoreAllPressedKeysUntilRelease;
		Options.bForceImmediately                 = Request.bForceImmediately;
		Options.bNotifyUserSettings               = Request.bNotifyUserSettings;
		return Options;
	}

	static FInputActionValue MakeActionValue(const UInputAction& Action, const FVector& Value)
	{
		return FInputActionValue(Action.ValueType, Value);
	}

	static void ReportMappingContextState(FCommandContext& Context, const UInputMappingContext& MappingContext)
	{
		int32 FoundPriority = 0;
		Context.Response.bHasMappingContext = Context.Subsystem.HasMappingContext(&MappingContext, FoundPriority);
		Context.Response.Priority = Context.Response.bHasMappingContext ? FoundPriority : 0;
	}

	static void ReportInputMode(FCommandContext& Context)
	{
		Context.Response.InputModeTags.Reset();
		for (const FGameplayTag& Tag : Context.Subsystem.GetInputMode().GetGameplayTagArray())
		{
			Context.Response.InputModeTags.Add(Tag.ToString());
		}
	}

	static FString DescribeMappingQueryIssue(const FMappingQueryIssue& Issue)
	{
		const FString IssueName = StaticEnum<EMappingQueryIssue>()->GetValueOrBitfieldAsString(static_cast<int64>(Issue.Issue));
		const FString ContextName = Issue.BlockingContext ? Issue.BlockingContext->GetName() : TEXT("None");
		const FString ActionName = Issue.BlockingAction ? Issue.BlockingAction->GetName() : TEXT("None");
		return FString::Printf(TEXT("%s: %s / %s"), *IssueName, *ContextName, *ActionName);
	}

	static bool ExecuteOperation(FCommandContext& Context)
	{
		using EOperation = EInputDebugEnhancedInputOperation;

		const FPlayerInputDebuggerEnhancedInputCommandRequest& Request = Context.Request;
		UEnhancedInputLocalPlayerSubsystem& Subsystem = Context.Subsystem;

		switch (Request.Operation)
		{
		case EOperation::AddMappingContext:
		{
			const UInputMappingContext* MappingContext = ResolveMappingContext(Context);
			if (!MappingContext)
			{
				return false;
			}
			Subsystem.AddMappingContext(MappingContext, Request.Priority, MakeModifyContextOptions(Request));
			ReportMappingContextState(Context, *MappingContext);
			return true;
		}

		case EOperation::RemoveMappingContext:
		{
			const UInputMappingContext* MappingContext = ResolveMappingContext(Context);
			if (!MappingContext)
			{
				return false;
			}
			Subsystem.RemoveMappingContext(MappingContext, MakeModifyContextOptions(Request));
			ReportMappingContextState(Context, *MappingContext);
			return true;
		}

		case EOperation::ClearAllMappings:
			Subsystem.ClearAllMappings();
			return true;

		case EOperation::RequestRebuildControlMappings:
			Subsystem.RequestRebuildControlMappings(MakeModifyContextOptions(Request), static_cast<EInputMappingRebuildType>(Request.RebuildType));
			return true;

		case EOperation::HasMappingContext:
		{
			const UInputMappingContext* MappingContext = ResolveMappingContext(Context);
			if (!MappingContext)
			{
				return false;
			}
			ReportMappingContextState(Context, *MappingContext);
			return true;
		}

		case EOperation::GetInputMode:
			ReportInputMode(Context);
			return true;

		case EOperation::SetInputMode:
		case EOperation::AppendTagsToInputMode:
		case EOperation::RemoveTagsFromInputMode:
		{
			FGameplayTagContainer Tags;
			if (!ResolveTags(Context, Tags))
			{
				return false;
			}
			const FModifyContextOptions Options = MakeModifyContextOptions(Request);
			if (Request.Operation == EOperation::SetInputMode)
			{
				Subsystem.SetInputMode(Tags, Options);
			}
			else if (Request.Operation == EOperation::AppendTagsToInputMode)
			{
				Subsystem.AppendTagsToInputMode(Tags, Options);
			}
			else
			{
				Subsystem.RemoveTagsFromInputMode(Tags, Options);
			}
			ReportInputMode(Context);
			return true;
		}

		case EOperation::InjectInputForAction:
		case EOperation::StartContinuousInputInjectionForAction:
		{
			const UInputAction* Action = ResolveInputAction(Context);
			TArray<UInputModifier*> Modifiers;
			TArray<UInputTrigger*> Triggers;
			if (!Action || !InstantiateModifiersAndTriggers(Context, Modifiers, Triggers))
			{
				return false;
			}
			const FInputActionValue Value = MakeActionValue(*Action, Request.Value);
			if (Request.Operation == EOperation::InjectInputForAction)
			{
				Subsystem.InjectInputForAction(Action, Value, Modifiers, Triggers);
			}
			else
			{
				Subsystem.StartContinuousInputInjectionForAction(Action, Value, Modifiers, Triggers);
			}
			return true;
		}

		case EOperation::InjectInputForPlayerMapping:
		case EOperation::StartContinuousInputInjectionForPlayerMapping:
		{
			const UInputAction* Action = ResolveMappedAction(Context);
			TArray<UInputModifier*> Modifiers;
			TArray<UInputTrigger*> Triggers;
			if (!Action || !InstantiateModifiersAndTriggers(Context, Modifiers, Triggers))
			{
				return false;
			}
			const FInputActionValue Value = MakeActionValue(*Action, Request.Value);
			if (Request.Operation == EOperation::InjectInputForPlayerMapping)
			{
				Subsystem.InjectInputForPlayerMapping(Request.MappingName, Value, Modifiers, Triggers);
			}
			else
			{
				Subsystem.StartContinuousInputInjectionForPlayerMapping(Request.MappingName, Value, Modifiers, Triggers);
			}
			return true;
		}

		case EOperation::UpdateValueOfContinuousInputInjectionForAction:
		{
			const UInputAction* Action = ResolveInputAction(Context);
			if (!Action)
			{
				return false;
			}
			Subsystem.UpdateValueOfContinuousInputInjectionForAction(Action, MakeActionValue(*Action, Request.Value));
			return true;
		}

		case EOperation::UpdateValueOfContinuousInputInjectionForPlayerMapping:
		{
			const UInputAction* Action = ResolveMappedAction(Context);
			if (!Action)
			{
				return false;
			}
			Subsystem.UpdateValueOfContinuousInputInjectionForPlayerMapping(Request.MappingName, MakeActionValue(*Action, Request.Value));
			return true;
		}

		case EOperation::StopContinuousInputInjectionForAction:
		{
			const UInputAction* Action = ResolveInputAction(Context);
			if (!Action)
			{
				return false;
			}
			Subsystem.StopContinuousInputInjectionForAction(Action);
			return true;
		}

		case EOperation::StopContinuousInputInjectionForPlayerMapping:
			if (!ResolveMappedAction(Context))
			{
				return false;
			}
			Subsystem.StopContinuousInputInjectionForPlayerMapping(Request.MappingName);
			return true;

		case EOperation::QueryKeysMappedToAction:
		{
			const UInputAction* Action = ResolveInputAction(Context);
			if (!Action)
			{
				return false;
			}
			Context.Response.Keys = Subsystem.QueryKeysMappedToAction(Action);
			return true;
		}

		case EOperation::QueryMapKeyInActiveContextSet:
		{
			const UInputMappingContext* MappingContext = ResolveMappingContext(Context);
			const UInputAction* Action = MappingContext ? ResolveInputAction(Context) : nullptr;
			if (!Action)
			{
				return false;
			}
			if (!Request.Key.IsValid())
			{
				return Context.Fail(Request.Key.GetFName().IsNone()
					? FString(TEXT("Key is required."))
					: FString::Printf(TEXT("'%s' is not a registered key name."), *Request.Key.GetFName().ToString()));
			}

			TArray<FMappingQueryIssue> Issues;
			const EMappingQueryResult Result = Subsystem.QueryMapKeyInActiveContextSet(MappingContext, Action, Request.Key, Issues,
				static_cast<EMappingQueryIssue>(Request.BlockingIssueFlags & EMappingQueryIssueFlags::StandardFatal));
			Context.Response.MappingQueryResult = StaticEnum<EMappingQueryResult>()->GetNameStringByValue(static_cast<int64>(Result));
			for (const FMappingQueryIssue& Issue : Issues)
			{
				Context.Response.MappingQueryIssues.Add(DescribeMappingQueryIssue(Issue));
			}
			return true;
		}

		case EOperation::None:
		default:
			return Context.Fail(FString::Printf(TEXT("Unknown Enhanced Input operation %d. The debugger tool may be newer than this instance."), static_cast<int32>(Request.Operation)));
		}
	}
}

void ExecuteEnhancedInputCommand(const FPlayerInputDebuggerEnhancedInputCommandRequest& Request, APlayerController* PC, FPlayerInputDebuggerEnhancedInputCommandResponse& OutResponse)
{
	OutResponse = FPlayerInputDebuggerEnhancedInputCommandResponse();
	OutResponse.CommandId = Request.CommandId;
	OutResponse.Operation = Request.Operation;

	if (!PC)
	{
		OutResponse.Error = (Request.PlayerControllerId == INDEX_NONE)
			? TEXT("No local player controller to target.")
			: FString::Printf(TEXT("Player controller %d was not found."), Request.PlayerControllerId);
		return;
	}
	OutResponse.PlayerControllerId = static_cast<int32>(PC->GetUniqueID());

	const ULocalPlayer* LocalPlayer = PC->GetLocalPlayer();
	UEnhancedInputLocalPlayerSubsystem* Subsystem = LocalPlayer ? LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
	if (!Subsystem)
	{
		OutResponse.Error = LocalPlayer
			? TEXT("The player controller's local player has no Enhanced Input subsystem.")
			: TEXT("The player controller has no local player (remote controller or dedicated server).");
		return;
	}

	Private::FCommandContext Context{ Request, OutResponse, *Subsystem };
	OutResponse.bSuccess = Private::ExecuteOperation(Context);
}

}
