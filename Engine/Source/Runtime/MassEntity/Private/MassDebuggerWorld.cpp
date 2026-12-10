// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassDebuggerWorld.h"
#include "Mass/Debugger.h"
#include "Mass/ExecutionContext.h"

#if WITH_MASSENTITY_DEBUG

#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassWorldUtils.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"

/**
 * World- and engine-bound side of the Mass debugger: debug-draw world resolution and the world-flavored
 * console commands. Kept separate from MassDebugger.cpp, which stays free of Engine-module dependencies.
 */
namespace UE::Mass::Debug
{
	enum class EServerPIEDebugDrawMode : uint8
	{
		Default = 0,			// Attempt to draw server in server world, overal debug drawing unaffected
		ReplaceClient = 1,		// Draw server in client world, replace client debug drawing
		AppendToClient = 2,		// Draw server in client world, add to client debug drawing
	};

	int32 ServerPIEDebugDrawMode = static_cast<int32>(EServerPIEDebugDrawMode::Default);
	FAutoConsoleVariableRef CVarServerPIEDebugDrawMode(
		TEXT("mass.debug.ServerPIEDebugDrawMode"), ServerPIEDebugDrawMode
			, TEXT("If enabled will (where supported) draw server's debug drawing in the PIE's client view\n"
			" 0 - default, debug drawing unaffected\n"
			" 1 - will draw only server information\n"
			" 2 - will draw both client and server\n"
			"Non-networked modes are not affected")
			, ECVF_Cheat);

	UWorld* GetDebugDrawWorld(const FMassExecutionContext& Context)
	{
		UWorld* World = Context.GetWorld();
#if WITH_EDITOR
		if (GIsEditor && World)
		{
			//                    | Default  | ReplaceClient | AppendToClient |
			// NM_Standalone      | Allow    | Allow            | Allow           |
			// NM_DedicatedServer | Suppress | Redirect         | Redirect        |
			// NM_ListenServer    | Allow    | Redirect         | Redirect        |
			// NM_Client          | Allow    | Suppress         | Allow           |

			enum class EDrawStatus
			{
				Allow,
				Suppress,
				Redirect,
			};

			const ENetMode NetMode = World->GetNetMode();
			EServerPIEDebugDrawMode DrawMode = static_cast<EServerPIEDebugDrawMode>(FMath::Clamp(ServerPIEDebugDrawMode, 0, 2));

			EDrawStatus DrawStatus;
			switch (NetMode)
			{
				default: // falling though on purpose
				case NM_Standalone:
					DrawStatus = EDrawStatus::Allow;
					break;

				case NM_DedicatedServer:
					DrawStatus = (DrawMode == EServerPIEDebugDrawMode::Default)
						? EDrawStatus::Suppress
						: EDrawStatus::Redirect;
					break;

				case NM_ListenServer:
					DrawStatus = (DrawMode == EServerPIEDebugDrawMode::Default)
						? EDrawStatus::Allow
						: EDrawStatus::Redirect;
					break;

				case NM_Client:
					DrawStatus = (DrawMode == EServerPIEDebugDrawMode::ReplaceClient)
						? EDrawStatus::Suppress
						: EDrawStatus::Allow;
					break;
			}

			switch (DrawStatus)
			{
				case EDrawStatus::Allow:
					break;

				case EDrawStatus::Suppress:
					World = nullptr;
					break;

				case EDrawStatus::Redirect:
					for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
					{
						UWorld* LocalWorld = WorldContext.World();
						if (LocalWorld && LocalWorld->GetNetMode() == NM_Client)
						{
							World = LocalWorld;
							break;
						}
					}
					break;
			}
		}
#endif // WITH_EDITOR
		return World;
	}

	FAutoConsoleCommandWithWorldArgsAndOutputDevice PrintEntityFragmentsCmd(
		TEXT("mass.PrintEntityFragments"),
		TEXT("Prints all fragment types and values (uproperties) for the specified Entity index"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
			[](const TArray<FString>& Params, UWorld* World, FOutputDevice& Ar)
			{
				check(World);
				if (Params.Num() == 0)
				{
					Ar.Logf(ELogVerbosity::Error, TEXT("Missing `index` parameter"));
				}
				else if (UMassEntitySubsystem* EntityManager = World->GetSubsystem<UMassEntitySubsystem>())
				{
					int32 Index = INDEX_NONE;
					if (LexTryParseString<int32>(Index, *Params[0]))
					{
						FMassDebugger::OutputEntityDescription(Ar, EntityManager->GetEntityManager(), Index);
					}
					else
					{
						Ar.Logf(ELogVerbosity::Error, TEXT("Entity index parameter must be an integer"));
					}
				}
				else
				{
					Ar.Logf(ELogVerbosity::Error, TEXT("Failed to find MassEntitySubsystem for world %s"), *GetPathNameSafe(World));
				}
			})
	);

	FAutoConsoleCommandWithWorldArgsAndOutputDevice LogArchetypesCmd(
		TEXT("mass.LogArchetypes"),
		TEXT("Dumps description of archetypes to log. Optional parameter controls whether to include or exclude non-occupied archetypes. Defaults to 'include'."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Params, UWorld*, FOutputDevice& Ar)
			{
				const TIndirectArray<FWorldContext>& WorldContexts = GEngine->GetWorldContexts();
				for (const FWorldContext& Context : WorldContexts)
				{
					UWorld* World = Context.World();
					if (World == nullptr || World->IsPreviewWorld())
					{
						continue;
					}

					Ar.Logf(ELogVerbosity::Log, TEXT("Dumping description of archetypes for world: %s (%s - %s)"),
						*GetPathNameSafe(World),
						LexToString(World->WorldType),
						*ToString(World->GetNetMode()));

					if (UMassEntitySubsystem* EntityManager = World->GetSubsystem<UMassEntitySubsystem>())
					{
						bool bIncludeEmpty = true;
						if (Params.Num())
						{
							LexTryParseString(bIncludeEmpty, *Params[0]);
						}
						Ar.Logf(ELogVerbosity::Log, TEXT("Include empty archetypes: %s"), bIncludeEmpty ? TEXT("TRUE") : TEXT("FALSE"));
						EntityManager->GetEntityManager().DebugGetArchetypesStringDetails(Ar, bIncludeEmpty);
					}
					else
					{
						Ar.Logf(ELogVerbosity::Error, TEXT("Failed to find MassEntitySubsystem for world: %s (%s - %s)"),
							*GetPathNameSafe(World),
							LexToString(World->WorldType),
							*ToString(World->GetNetMode()));
					}
				}
			})
	);

	// @todo these console commands will be reparented to "massentities" domain once we rename and shuffle the modules around
	FAutoConsoleCommandWithWorld RecacheQueries(
		TEXT("mass.RecacheQueries"),
		TEXT("Forces EntityQueries to recache their valid archetypes"),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* InWorld)
			{
				check(InWorld);
				if (UMassEntitySubsystem* System = InWorld->GetSubsystem<UMassEntitySubsystem>())
				{
					System->GetMutableEntityManager().DebugForceArchetypeDataVersionBump();
				}
			}
	));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice LogFragmentSizes(
		TEXT("mass.LogFragmentSizes"),
		TEXT("Logs all the fragment types being used along with their sizes."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Params, UWorld* World, FOutputDevice& Ar)
			{
				for (const TWeakObjectPtr<const UScriptStruct>& WeakStruct : FMassFragmentBitSet::DebugGetAllStructTypes())
				{
					if (const UScriptStruct* StructType = WeakStruct.Get())
					{
						Ar.Logf(ELogVerbosity::Log, TEXT("%s, size: %d"), *StructType->GetName(), StructType->GetStructureSize());
					}
				}
			})
	);

	FAutoConsoleCommandWithWorldArgsAndOutputDevice LogMemoryUsage(
		TEXT("mass.LogMemoryUsage"),
		TEXT("Logs how much memory the mass entity system uses"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Params, UWorld* World, FOutputDevice& Ar)
			{
				check(World);
				if (UMassEntitySubsystem* System = World->GetSubsystem<UMassEntitySubsystem>())
				{
					FResourceSizeEx CumulativeResourceSize;
					System->GetResourceSizeEx(CumulativeResourceSize);
					Ar.Logf(ELogVerbosity::Log, TEXT("MassEntity system uses: %d bytes"), CumulativeResourceSize.GetDedicatedSystemMemoryBytes());
				}
			}));

	static FAutoConsoleCommandWithWorldAndArgs DestroyEntity(
		TEXT("mass.debug.DestroyEntity"),
		TEXT("ID of a Mass entity that we want to destroy.")
		TEXT("Usage: \"mass.debug.DestoryEntity <Entity>\""),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() != 1)
		{
			UE_LOGF(LogConsoleResponse, Display, "Error: Expecting 1 parameter");
			return;
		}

		int32 ID = INDEX_NONE;
		if (!LexTryParseString<int32>(ID, *Args[0]))
		{
			UE_LOGF(LogConsoleResponse, Display, "Error: parameter must be an integer");
			return;
		}

		if (!World)
		{
			UE_LOGF(LogConsoleResponse, Display, "Error: invalid world");
			return;
		}

		FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(*World);
		FMassEntityHandle EntityToDestroy = EntityManager.CreateEntityIndexHandle(ID);
		if (!EntityToDestroy.IsSet())
		{
			UE_LOGF(LogConsoleResponse, Display, "Error: cannot find entity for this index");
			return;
		}

		EntityManager.Defer().DestroyEntity(EntityToDestroy);
	}));

	static FAutoConsoleCommandWithWorldAndArgs SetDebugEntity(
		TEXT("mass.debug.DebugEntity"),
		TEXT("ID of a Mass entity that we want to debug.")
		TEXT("Note that this call results in the same behavior as if the entity was picked via the Mass GameplayDebugger's category.")
		TEXT("Usage: \"mass.debug.DebugEntity <Entity>\""),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World)
			{
				UE_LOGF(LogConsoleResponse, Display, "Error: invalid world");
				return;
			}

			int32 ID = INDEX_NONE;
			if (Args.Num() > 0)
			{
				LexTryParseString<int32>(ID, *Args[0]);
			}

			SetDebugEntityRange(ID, ID);

			FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(*World);
			FMassEntityHandle EntityToDebug = EntityManager.CreateEntityIndexHandle(ID);
			if (!EntityToDebug.IsSet() && ID != INDEX_NONE)
			{
				UE_LOGF(LogConsoleResponse, Display, "Cannot find entity for this index, clearing current selection");
				return;
			}

			FMassDebugger::SelectEntity(EntityManager, EntityToDebug);
		}
	));

	const UScriptStruct* FindElementTypeByName(const FString& PartialFragmentName)
	{
		const UScriptStruct* Result = nullptr;
#if WITH_STRUCTUTILS_DEBUG
		Result = FMassFragmentBitSet::DebugFindTypeByPartialName(PartialFragmentName);
		if (Result == nullptr)
		{
			Result = FMassSharedFragmentBitSet::DebugFindTypeByPartialName(PartialFragmentName);
		}
		if (Result == nullptr)
		{
			Result = FMassConstSharedFragmentBitSet::DebugFindTypeByPartialName(PartialFragmentName);
		}
#endif // WITH_STRUCTUTILS_DEBUG
		return Result;
	}

	static FAutoConsoleCommandWithWorldAndArgs SetFragmentBreakpoint(
		TEXT("mass.debug.SetFragmentBreakpoint"),
		TEXT("Enables fragment write break-point on an arbitrary number of fragment types, on the selected entity (see `mass.debug.DebugEntity`).")
		TEXT("Usage: `mass.debug.SetFragmentBreakpoint <FragmentTypeName> <FragmentTypeName2> <FragmentTypeName3> <...>`"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World)
			{
				UE_LOGF(LogConsoleResponse, Display, "Error: invalid world");
				return;
			}

			if (Args.Num() == 0)
			{
				UE_LOGF(LogConsoleResponse, Display, "No fragment types indicated");
			}
			else
			{
				FMassEntityManager& EntityManager = Utils::GetEntityManagerChecked(*World);
				FMassEntityHandle SelectedEntity = FMassDebugger::GetSelectedEntity(EntityManager);
				if (SelectedEntity.IsValid())
				{
					for (const FString& PartialFragmentName : Args)
					{
						if (const UScriptStruct* FragmentType = FindElementTypeByName(PartialFragmentName))
						{
							FMassDebugger::SetFragmentWriteBreakpoint(EntityManager, FragmentType, SelectedEntity);
						}
						else
						{
							UE_LOGF(LogConsoleResponse, Display, "Warning: Unable to find element type %ls", *PartialFragmentName);
						}
					}
				}
				else
				{
					UE_LOGF(LogConsoleResponse, Display, "Warning: No entity selected, no break points set");
				}
			}
		}
	));

	static FAutoConsoleCommandWithWorldAndArgs ClearFragmentBreakpoint(
		TEXT("mass.debug.ClearFragmentBreakpoint"),
		TEXT("Clears fragment write break-point on an arbitrary number of fragment types, on the selected entity (see `mass.debug.DebugEntity`).")
		TEXT("If no entity is currently selected then the call will clear the type breakpoints on all entities.")
		TEXT("Usage: `mass.debug.ClearFragmentBreakpoint <FragmentTypeName> <FragmentTypeName2> <FragmentTypeName3> <...>`"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World)
			{
				UE_LOGF(LogConsoleResponse, Display, "Error: invalid world");
				return;
			}

			if (Args.Num() == 0)
			{
				UE_LOGF(LogConsoleResponse, Display, "No fragment types indicated");
			}
			else
			{
				FMassEntityManager& EntityManager = Utils::GetEntityManagerChecked(*World);
				FMassEntityHandle SelectedEntity = FMassDebugger::GetSelectedEntity(EntityManager);
				const bool bEntityValid = SelectedEntity.IsValid();

				for (const FString& PartialFragmentName : Args)
				{
					if (const UScriptStruct* FragmentType = FindElementTypeByName(PartialFragmentName))
					{
						bEntityValid
							? FMassDebugger::ClearFragmentWriteBreak(EntityManager, FragmentType, SelectedEntity)
							: FMassDebugger::ClearFragmentWriteBreak(EntityManager, FragmentType, FMassEntityHandle());
					}
					else
					{
						UE_LOGF(LogConsoleResponse, Display, "Warning: Unable to find element type %ls", *PartialFragmentName);
					}
				}
			}
		}
	));

} // namespace UE::Mass::Debug

#else // WITH_MASSENTITY_DEBUG

namespace UE::Mass::Debug
{
	UWorld* GetDebugDrawWorld(const FMassExecutionContext& Context)
	{
		return Context.GetWorld();
	}
} // namespace UE::Mass::Debug

#endif // WITH_MASSENTITY_DEBUG
