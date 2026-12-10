// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraTypeChangeListener.h"

#include "Containers/Array.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Editor/Transactor.h"
#include "Kismet2/EnumEditorUtils.h"
#include "Kismet2/StructureEditorUtils.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ITransaction.h"
#include "Misc/PackageName.h"
#include "Misc/StringBuilder.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemCompilingManager.h"
#include "NiagaraTypeRegistry.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/Package.h"
#include "UObject/UObjectBase.h"
#include "UObject/PackageReload.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"

namespace NiagaraTypeChangeListenerLocal
{
	// Waits for every system's active compiles, and for the translation of aborted ones, which their systems no longer track.
	// Compiles requested after the change see the new type. Returns false, having waited for nothing, off the game thread.
	bool FinishCompiles()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(NiagaraTypeChangeListener_FinishCompiles);
		// Content paths can be mounted and dismounted from any thread, but waiting on compiles needs the game thread
		if (!ensureMsgf(IsInGameThread(), TEXT("Niagara type change listener can't finish compiles off the game thread")))
		{
			return false;
		}

		for (TObjectIterator<UNiagaraSystem> SystemIterator; SystemIterator; ++SystemIterator)
		{
			UNiagaraSystem* System = *SystemIterator;
			if (System->HasActiveCompilations())
			{
				// GPU shaders compile from HLSL that's already translated, so they don't read the registry
				System->WaitForCompilationComplete(false);
			}
		}
		FNiagaraSystemCompilingManager::Get().WaitForAbortedCompileWorkers();
		return true;
	}

	// Only compile tasks read types on workers, so without one there's nothing to finish, and the hooks skip scanning the
	// registry. The legacy compile path translates on the game thread.
	bool HasCompilesInFlight()
	{
		return FNiagaraSystemCompilingManager::Get().HasAnyCompiles();
	}

	// Mounts and dismounts also happen during engine shutdown and GC, where finishing compiles would tick the compiling manager
	bool CanFinishCompilesForMount()
	{
		return !GExitPurge && UObjectInitialized() && !IsGarbageCollecting();
	}

	// Whether a registered type, unmounted ones included, is in a package under AssetPath
	bool HasRegisteredTypeUnderPath(const FString& AssetPath)
	{
		return FNiagaraTypeRegistry::AnyRegisteredTypeObject([&AssetPath](const UObject& TypeObject)
		{
			TStringBuilder<256> PackageName;
			TypeObject.GetPackage()->GetFName().ToString(PackageName);
			return PackageName.ToView().StartsWith(AssetPath);
		});
	}

	// Whether Outer has a member of a struct or enum type that Predicate accepts, directly or through a member struct
	bool StructUses(const UStruct& Outer, TFunctionRef<bool(const UField&)> Predicate)
	{
		for (TFieldIterator<FProperty> PropertyIterator(&Outer); PropertyIterator; ++PropertyIterator)
		{
			const UScriptStruct* MemberStruct = nullptr;
			const UField* MemberType = nullptr;
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(*PropertyIterator))
			{
				MemberStruct = StructProperty->Struct;
				MemberType = MemberStruct;
			}
			else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(*PropertyIterator))
			{
				MemberType = EnumProperty->GetEnum();
			}
			else if (const FByteProperty* ByteProperty = CastField<FByteProperty>(*PropertyIterator))
			{
				MemberType = ByteProperty->Enum;
			}

			if ((MemberType && Predicate(*MemberType)) || (MemberStruct && StructUses(*MemberStruct, Predicate)))
			{
				return true;
			}
		}
		return false;
	}

	// Whether changing Object changes a registered type: Object is one, is inside one (a user struct's editor data), or is a
	// struct or enum that a registered struct has a member of, which the struct compiler rewrites along with it
	bool ChangesRegisteredType(const UObject& Object)
	{
		const UField* ChangedField = Cast<const UField>(&Object);
		return FNiagaraTypeRegistry::AnyRegisteredTypeObject([&Object, ChangedField](const UObject& TypeObject)
		{
			if (&TypeObject == &Object || Object.IsIn(&TypeObject))
			{
				return true;
			}
			const UScriptStruct* TypeStruct = Cast<const UScriptStruct>(&TypeObject);
			return ChangedField && TypeStruct && StructUses(*TypeStruct, [ChangedField](const UField& MemberType) { return &MemberType == ChangedField; });
		});
	}

	// The registry changes a slot only when a type is registered again at its path or during GC. Each hook runs on the game
	// thread before one of those, or before a type is changed in place, so finishing compiles there means no worker reads a
	// type while it changes.
	class FListener final : public FStructureEditorUtils::INotifyOnStructChanged, public FEnumEditorUtils::INotifyOnEnumChanged
	{
	public:
		FListener()
		{
			FCoreUObjectDelegates::OnPackageReloaded.AddRaw(this, &FListener::OnPackageReloaded);
			FCoreUObjectDelegates::GetPreGarbageCollectDelegate().AddRaw(this, &FListener::OnPreGarbageCollect);
			FPackageName::OnContentPathMounted().AddRaw(this, &FListener::OnContentPathMounted);
			FPackageName::OnContentPathDismounted().AddRaw(this, &FListener::OnContentPathDismounted);
			if (GEditor)
			{
				OnPostEngineInit();
			}
			else
			{
				FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FListener::OnPostEngineInit);
			}
		}

		virtual ~FListener() override
		{
			FCoreUObjectDelegates::OnPackageReloaded.RemoveAll(this);
			FCoreUObjectDelegates::GetPreGarbageCollectDelegate().RemoveAll(this);
			FPackageName::OnContentPathMounted().RemoveAll(this);
			FPackageName::OnContentPathDismounted().RemoveAll(this);
			FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
			if (UTransBuffer* TransBuffer = UndoBuffer.Get())
			{
				TransBuffer->OnBeforeRedoUndo().RemoveAll(this);
			}
		}

		// User defined structs and enums are edited in place, so the registry's object never changes and only this tells us
		virtual void PreChange(const UUserDefinedStruct* Changed, FStructureEditorUtils::EStructureEditorChangeInfo ChangedType) override
		{
			if (Changed && HasCompilesInFlight() && ChangesRegisteredType(*Changed))
			{
				FinishCompiles();
			}
		}

		virtual void PostChange(const UUserDefinedStruct* Changed, FStructureEditorUtils::EStructureEditorChangeInfo ChangedType) override
		{
		}

		virtual void PreChange(const UUserDefinedEnum* Changed, FEnumEditorUtils::EEnumEditorChangeInfo ChangedType) override
		{
			if (Changed && HasCompilesInFlight() && ChangesRegisteredType(*Changed))
			{
				FinishCompiles();
			}
		}

		virtual void PostChange(const UUserDefinedEnum* Changed, FEnumEditorUtils::EEnumEditorChangeInfo ChangedType) override
		{
		}

	private:
		void OnPostEngineInit()
		{
			if (UTransBuffer* TransBuffer = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr)
			{
				TransBuffer->OnBeforeRedoUndo().AddRaw(this, &FListener::OnBeforeRedoUndo);
				UndoBuffer = TransBuffer;
			}
		}

		// Undo and redo restore a type's data in place without sending the struct or enum change notifications first
		void OnBeforeRedoUndo(const FTransactionContext& TransactionContext)
		{
			if (!HasCompilesInFlight())
			{
				return;
			}
			UTransBuffer* TransBuffer = UndoBuffer.Get();
			const FTransaction* Transaction = TransBuffer ? TransBuffer->GetTransaction(TransBuffer->FindTransactionIndex(TransactionContext.TransactionId)) : nullptr;
			if (Transaction == nullptr)
			{
				return;
			}
			TArray<UObject*> TransactionObjects;
			Transaction->GetTransactionObjects(TransactionObjects);
			for (const UObject* Object : TransactionObjects)
			{
				if (Object && ChangesRegisteredType(*Object))
				{
					FinishCompiles();
					return;
				}
			}
		}

		// The reload loads new objects at the types' paths, and their slots move to them. A registered struct with a member of
		// a type in the package has that member repointed.
		void OnPackageReloaded(const EPackageReloadPhase Phase, FPackageReloadedEvent* Event)
		{
			const UPackage* OldPackage = (Phase == EPackageReloadPhase::PrePackageLoad && Event) ? Event->GetOldPackage() : nullptr;
			if (OldPackage && HasCompilesInFlight() && FNiagaraTypeRegistry::AnyRegisteredTypeObject([OldPackage](const UObject& TypeObject)
				{
					const UScriptStruct* TypeStruct = Cast<const UScriptStruct>(&TypeObject);
					return TypeObject.GetPackage() == OldPackage
						|| (TypeStruct && StructUses(*TypeStruct, [OldPackage](const UField& MemberType) { return MemberType.GetPackage() == OldPackage; }));
				}))
			{
				FinishCompiles();
			}
		}

		// A remounted plugin's types are registered again at their old paths, which rebinds the slots its unmount left
		void OnContentPathMounted(const FString& AssetPath, const FString& FileSystemPath)
		{
			if (CanFinishCompilesForMount() && HasCompilesInFlight() && HasRegisteredTypeUnderPath(AssetPath))
			{
				FinishCompiles();
			}
		}

		// A compile in flight roots the types it uses, which would keep an unloading plugin's packages alive through the
		// unload's leak check, and that marks their objects as garbage. The plugin manager dismounts the content path after the
		// registry lets go of the plugin's types and before that check. Finished and aborted compiles release their types only
		// when the manager removes their tasks, which can be after their DDC write or, for an aborted one that was translating,
		// after its compile, so the manager is advanced here until they're gone rather than on its next tick.
		void OnContentPathDismounted(const FString& AssetPath, const FString& FileSystemPath)
		{
			if (CanFinishCompilesForMount() && HasCompilesInFlight() && HasRegisteredTypeUnderPath(AssetPath))
			{
				if (FinishCompiles())
				{
					FNiagaraSystemCompilingManager::Get().RemoveFinishedCompiles();
				}
			}
		}

		// Force delete, consolidation and the reload's reference fix-up replace references to a type, and the registry acts on
		// that during GC. The GC lock isn't held yet, so compiles can finish.
		void OnPreGarbageCollect()
		{
			if (HasCompilesInFlight() && FNiagaraTypeRegistry::HasTypeChangesPendingGC())
			{
				FinishCompiles();
			}
		}

		TWeakObjectPtr<UTransBuffer> UndoBuffer;
	};

	TUniquePtr<FListener> GListener;
}

namespace UE::Niagara::TypeChangeListener
{
	void Startup()
	{
		NiagaraTypeChangeListenerLocal::GListener = MakeUnique<NiagaraTypeChangeListenerLocal::FListener>();
	}

	void Shutdown()
	{
		NiagaraTypeChangeListenerLocal::GListener.Reset();
	}
}
