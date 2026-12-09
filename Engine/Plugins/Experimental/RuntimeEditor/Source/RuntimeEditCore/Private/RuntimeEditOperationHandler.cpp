// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditOperationHandler.h"

#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AssertionMacros.h"
#include "Misc/StringBuilder.h"
#include "RuntimeEditCoreLog.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

namespace UE::RuntimeEdit
{
	namespace Private
	{
		static TMap<FName, TSharedRef<IOperationHandler>>& GetOperationHandlers()
		{
			static TMap<FName, TSharedRef<IOperationHandler>> OperationHandlers;
			return OperationHandlers;
		}

		static_assert(MaxObjectPathLength < NAME_SIZE - 64, "Leave room for the PIE prefix.");

		/**
		 * Whether each part of ObjectPath is an existing name. Where names keep their case, also spelled as it exists, since another
		 * spelling would be added as a name of its own.
		 */
		static bool DoAllNamesExist(FStringView ObjectPath)
		{
#if WITH_CASE_PRESERVING_NAME
			TStringBuilder<NAME_SIZE> FoundName;
#endif
			int32 PartStart = 0;
			for (int32 Index = 0; Index <= ObjectPath.Len(); ++Index)
			{
				if (Index < ObjectPath.Len() && ObjectPath[Index] != TEXT('.') && ObjectPath[Index] != TEXT(':'))
				{
					continue;
				}

				const FStringView Part = ObjectPath.Mid(PartStart, Index - PartStart);
				const FName Found(Part, FNAME_Find);
				if (Part.IsEmpty() || Found.GetComparisonIndex().IsNone())
				{
					return false;
				}
#if WITH_CASE_PRESERVING_NAME
				Found.ToString(FoundName);
				if (!FoundName.ToView().Equals(Part, ESearchCase::CaseSensitive))
				{
					return false;
				}
#endif
				PartStart = Index + 1;
			}
			return true;
		}
	}

	UObject* IOperationHandler::ResolveTarget(const FOperationContext& Context, const FRuntimeEditTargetId& Target) const
	{
		return ResolveObjectTarget(Context.World, Target);
	}

	FOperationHandlerRegistration::FOperationHandlerRegistration(TSharedRef<IOperationHandler> InHandler)
		: Handler(MoveTemp(InHandler))
		, Operation(Handler->GetOperation())
	{
		check(IsInGameThread());
		if (Operation.IsNone())
		{
			UE_LOGF(LogRuntimeEdit, Error, "Refusing an edit operation handler that names no operation.");
			return;
		}

		TMap<FName, TSharedRef<IOperationHandler>>& OperationHandlers = Private::GetOperationHandlers();
		if (OperationHandlers.Contains(Operation))
		{
			UE_LOGF(LogRuntimeEdit, Error, "Refusing a second handler for edit operation '%ls'; the first stays.", *Operation.ToString());
			return;
		}

		OperationHandlers.Add(Operation, Handler);
		bRegistered = true;
	}

	FOperationHandlerRegistration::~FOperationHandlerRegistration()
	{
		check(IsInGameThread());
		if (!bRegistered)
		{
			return;
		}

		TMap<FName, TSharedRef<IOperationHandler>>& OperationHandlers = Private::GetOperationHandlers();
		const TSharedRef<IOperationHandler>* Registered = OperationHandlers.Find(Operation);
		if (Registered && *Registered == Handler)
		{
			OperationHandlers.Remove(Operation);
		}
	}

	TSharedPtr<IOperationHandler> FindOperationHandler(FName Operation)
	{
		if (!ensureMsgf(IsInGameThread(), TEXT("Edit operation handlers are found on the game thread only.")))
		{
			return nullptr;
		}

		if (const TSharedRef<IOperationHandler>* Registered = Private::GetOperationHandlers().Find(Operation))
		{
			return *Registered;
		}
		return nullptr;
	}

	UObject* ResolveObjectTarget(UWorld& World, const FRuntimeEditTargetId& Target)
	{
		if (!ensureMsgf(IsInGameThread(), TEXT("Edit targets are resolved on the game thread only.")))
		{
			return nullptr;
		}

		if (Target.Domain != TargetDomains::Object || Target.Id.IsEmpty() || Target.Id.Len() > MaxObjectPathLength || !Private::DoAllNamesExist(Target.Id))
		{
			return nullptr;
		}

		FSoftObjectPath ObjectPath(Target.Id);
#if WITH_EDITOR
		ObjectPath.FixupForPIE(World.GetPackage()->GetPIEInstanceID());
#endif

		UObject* TopLevelObject = FindObject<UObject>(ObjectPath.GetAssetPath());
		if (!TopLevelObject || TopLevelObject->IsTemplate())
		{
			return nullptr;
		}

		UObject* Object = TopLevelObject;
		const FString SubPath(ObjectPath.GetSubPathUtf8String());
		if (!SubPath.IsEmpty())
		{
			Object = FindObject<UObject>(TopLevelObject, *SubPath);
			if (!Object)
			{
				TopLevelObject->ResolveSubobject(*SubPath, Object, /*bLoadIfExists*/ false);
			}
		}

		if (!IsValid(Object) || Object->IsTemplate())
		{
			return nullptr;
		}

		bool bInActor = false;
		const UObject* Outer = Object;
		for (; Outer && !Outer->IsA<ULevel>(); Outer = Outer->GetOuter())
		{
			if (!IsValid(Outer))
			{
				return nullptr;
			}

			if (const AActor* Actor = Cast<AActor>(Outer))
			{
				if (Actor->IsActorBeingDestroyed())
				{
					return nullptr;
				}
				bInActor = true;
			}
		}

		const ULevel* Level = Cast<ULevel>(Outer);
		const bool bLevelCounts = Level && !Level->bIsBeingRemoved && (Level->bIsVisible || World.WorldType == EWorldType::Editor);
		return bInActor && bLevelCounts && Level->GetWorld() == &World ? Object : nullptr;
	}
}
