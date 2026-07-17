// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassSystem.h"
#include "Containers/Array.h"

DEFINE_TYPEBITSET(FMassSystemBitSet);

namespace UE::Mass
{
	namespace Private
	{
		/**
		 * Process-wide list of static subsystem wrappers, drained into each FTypeManager during RegisterBuiltInTypes().
		 * Not synchronized: entries are added only from UE_DEFINE_MASS_SUBSYSTEM_WRAPPER at static-initialization time
		 * (single-threaded module load), and read only later at world init (game thread, after all static init).
		 * Those phases don't overlap, so no locking is required.
		 */
		static TArray<FStaticSubsystemWrapperEntry>& GetStaticSubsystemWrapperRegistry()
		{
			static TArray<FStaticSubsystemWrapperEntry> Registry;
			return Registry;
		}
	} // namespace Private

	void RegisterStaticSubsystemWrapper(UClass* (*GetSubsystemClass)(), UScriptStruct* (*GetWrapperStruct)()
		, const bool bGameThreadOnly, const bool bThreadSafeWrite)
	{
		if (GetSubsystemClass == nullptr || GetWrapperStruct == nullptr)
		{
			return;
		}

		TArray<FStaticSubsystemWrapperEntry>& Registry = Private::GetStaticSubsystemWrapperRegistry();
		const bool bAlreadyRegistered = Registry.ContainsByPredicate(
			[GetSubsystemClass](const FStaticSubsystemWrapperEntry& Entry)
			{
				return Entry.GetSubsystemClass == GetSubsystemClass;
			});
		if (bAlreadyRegistered == false)
		{
			Registry.Add(FStaticSubsystemWrapperEntry{ GetSubsystemClass, GetWrapperStruct, bGameThreadOnly, bThreadSafeWrite });
		}
	}

	TConstArrayView<FStaticSubsystemWrapperEntry> GetStaticSubsystemWrappers()
	{
		return Private::GetStaticSubsystemWrapperRegistry();
	}
} // namespace UE::Mass
