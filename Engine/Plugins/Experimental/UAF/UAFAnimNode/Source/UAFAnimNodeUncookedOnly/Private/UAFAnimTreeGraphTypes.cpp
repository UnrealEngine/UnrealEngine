// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFAnimTreeGraphTypes.h"

#include "Algo/Reverse.h"
#include "Containers/Map.h"
#include "Modules/ModuleManager.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/UniquePtr.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace UE::UAF::UncookedOnly::AnimTreeGraph
{
	namespace Private
	{
		// The key UHT emits on a TInstancedStruct property, holding the element type's path name.
		static const FName NAME_BaseStruct("BaseStruct");

		// Label for base node descs etc that can't be created directly
		static const FName NAME_Hidden("Hidden");

		/**
		 * Whether StructProperty holds a TInstancedStruct of an anim node descriptor, with MetadataOwner supplying
		 * the BaseStruct key. For an array of instanced structs UHT puts that key on the array property rather than
		 * on its inner, hence the split.
		 *
		 * Resolving the path instead of string-comparing it - as GetBaseNodeAllowedStructs in UAFAnimNodeDescExDetails
		 * does - keeps an entry declared as TInstancedStruct<FUAFModifierAnimNodeDesc>, or any future narrower base,
		 * recognisable as a child.
		 */
		static bool IsInstancedDescProperty(const FProperty& MetadataOwner, const FStructProperty* StructProperty)
		{
			if (StructProperty == nullptr || StructProperty->Struct != FInstancedStruct::StaticStruct())
			{
				return false;
			}

			const FString* BasePath = MetadataOwner.FindMetaData(NAME_BaseStruct);
			if (BasePath == nullptr)
			{
				return false;
			}

			const UScriptStruct* BaseStruct = UClass::TryFindTypeSlow<UScriptStruct>(*BasePath);
			return BaseStruct != nullptr && BaseStruct->IsChildOf(FUAFAnimNodeDesc::StaticStruct());
		}

		struct FStructChildEntries
		{
			TArray<FUAFChildNodeEntry> Entries;
			TArray<const FProperty*> UnsupportedArrays;
		};

		/**
		 * Memoises the per-descriptor entry lists. The entries hold FProperty pointers, which Live Coding invalidates
		 * when it reinstances a struct, so the whole cache is dropped on reload.
		 */
		class FChildEntryCache
		{
		public:
			FChildEntryCache()
			{
				FCoreUObjectDelegates::ReloadCompleteDelegate.AddRaw(this, &FChildEntryCache::HandleReloadComplete);
			}

			const FStructChildEntries& Get(const UScriptStruct* DescStruct)
			{
				if (const TUniquePtr<FStructChildEntries>* Existing = Entries.Find(DescStruct))
				{
					return **Existing;
				}

				TUniquePtr<FStructChildEntries>& Added = Entries.Add(DescStruct, MakeUnique<FStructChildEntries>());
				GatherChildEntries(DescStruct, *Added);
				return *Added;
			}

			const FStructChildEntries& GetEmpty() const
			{
				return Empty;
			}

		private:
			static void GatherChildEntries(const UScriptStruct* DescStruct, FStructChildEntries& OutEntries)
			{
				// Visit base-most struct first, pins will be in declared order with parent struct pins first
				TArray<const UStruct*, TInlineAllocator<8>> InheritanceChain;
				for (const UStruct* Current = DescStruct; Current != nullptr; Current = Current->GetSuperStruct())
				{
					InheritanceChain.Add(Current);
				}
				Algo::Reverse(InheritanceChain);

				for (const UStruct* Current : InheritanceChain)
				{
					for (const FField* Field = Current->ChildProperties; Field != nullptr; Field = Field->Next)
					{
						const FProperty* Property = CastField<const FProperty>(Field);
						if (Property == nullptr || Property->HasAnyPropertyFlags(CPF_Deprecated))
						{
							continue;
						}

						if (const FStructProperty* StructProperty = CastField<const FStructProperty>(Property))
						{
							// Exact compare: nothing derives from FUAFAnimNodeDescEx.
							if (StructProperty->Struct == FUAFAnimNodeDescEx::StaticStruct())
							{
								OutEntries.Entries.Add({ StructProperty, StructProperty->GetFName(), EUAFChildNodeEntryKind::DescEx });
							}
							else if (IsInstancedDescProperty(*StructProperty, StructProperty))
							{
								OutEntries.Entries.Add({ StructProperty, StructProperty->GetFName(), EUAFChildNodeEntryKind::InstancedStruct });
							}
						}
						else if (const FArrayProperty* ArrayProperty = CastField<const FArrayProperty>(Property))
						{
							if (IsInstancedDescProperty(*ArrayProperty, CastField<const FStructProperty>(ArrayProperty->Inner)))
							{
								OutEntries.UnsupportedArrays.Add(ArrayProperty);
							}
						}
					}
				}
			}

			void HandleReloadComplete(EReloadCompleteReason Reason)
			{
				Entries.Reset();
			}

			TMap<const UScriptStruct*, TUniquePtr<FStructChildEntries>> Entries;
			FStructChildEntries Empty;
		};

		static FChildEntryCache& GetChildEntryCache()
		{
			static FChildEntryCache Cache;
			return Cache;
		}

		/**
		 * Memoises the placeable descriptor list, since building it walks every UScriptStruct in memory. Dropped when
		 * any module loads or unloads - a plugin can bring descriptor types with it - and on a reload, which
		 * reinstances the structs themselves.
		 */
		class FInstantiableDescStructCache
		{
		public:
			FInstantiableDescStructCache()
			{
				FCoreUObjectDelegates::ReloadCompleteDelegate.AddRaw(this, &FInstantiableDescStructCache::HandleReloadComplete);
				FModuleManager::Get().OnModulesChanged().AddRaw(this, &FInstantiableDescStructCache::HandleModulesChanged);
			}

			const TArray<const UScriptStruct*>& Get()
			{
				if (!bCached)
				{
					for (TObjectIterator<UScriptStruct> StructIt; StructIt; ++StructIt)
					{
						const UScriptStruct* Struct = *StructIt;
						if (Struct->IsChildOf(FUAFAnimNodeDesc::StaticStruct()) && !Struct->HasMetaData(NAME_Hidden))
						{
							Structs.Add(Struct);
						}
					}

					bCached = true;
				}

				return Structs;
			}

		private:
			void HandleReloadComplete(EReloadCompleteReason Reason)
			{
				Invalidate();
			}

			void HandleModulesChanged(FName ModuleName, EModuleChangeReason Reason)
			{
				Invalidate();
			}

			void Invalidate()
			{
				Structs.Reset();
				bCached = false;
			}

			TArray<const UScriptStruct*> Structs;
			bool bCached = false;
		};

		static const FStructChildEntries& GetEntriesChecked(const UScriptStruct* DescStruct)
		{
			FChildEntryCache& Cache = GetChildEntryCache();
			if (DescStruct == nullptr || !DescStruct->IsChildOf(FUAFAnimNodeDesc::StaticStruct()))
			{
				return Cache.GetEmpty();
			}

			return Cache.Get(DescStruct);
		}
	}

	TConstArrayView<FUAFChildNodeEntry> GetChildNodeEntries(const UScriptStruct* DescStruct)
	{
		return Private::GetEntriesChecked(DescStruct).Entries;
	}

	bool IsChildNodeEntryProperty(const FProperty* Property)
	{
		const FStructProperty* StructProperty = CastField<const FStructProperty>(Property);
		if (StructProperty == nullptr)
		{
			return false;
		}

		return StructProperty->Struct == FUAFAnimNodeDescEx::StaticStruct()
			|| Private::IsInstancedDescProperty(*StructProperty, StructProperty);
	}

	TConstArrayView<const FProperty*> GetUnsupportedChildArrays(const UScriptStruct* DescStruct)
	{
		return Private::GetEntriesChecked(DescStruct).UnsupportedArrays;
	}

	TArray<const UScriptStruct*> GetInstantiableDescStructs()
	{
		static Private::FInstantiableDescStructCache Cache;

		// Returned by value: a module load can drop the cache at any time, so no caller gets to hold a view into it.
		return Cache.Get();
	}
}
