// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "EditorShowFlags.h"

bool ShouldFlagsInGroupKeepDeclarationOrder(EShowFlagGroup InGroup)
{
	switch (InGroup)
	{
	case SFG_Lumen:
	case SFG_MegaLights:
		return true;
	default:
		return false;
	}
}

FShowFlagData::FShowFlagData(const FString& InName, const FText& InDisplayName, const uint32 InEngineShowFlagIndex, EShowFlagGroup InGroup )
	:	DisplayName( InDisplayName )
	,	EngineShowFlagIndex( InEngineShowFlagIndex )
	,	Group( InGroup )
{
	ShowFlagName = *InName;
}

FShowFlagData::FShowFlagData(const FString& InName, const FText& InDisplayName, const uint32 InEngineShowFlagIndex, EShowFlagGroup InGroup, const FInputChord& InInputChord)
	:	DisplayName( InDisplayName )
	,	EngineShowFlagIndex( InEngineShowFlagIndex )
	,	Group( InGroup )
	,	InputChord( InInputChord )
{
	ShowFlagName = *InName;
}

TArray<FShowFlagData>& GetShowFlagMenuItems()
{
	static TArray<FShowFlagData> OutShowFlags;

	static bool bInvalidated = false;
	static bool bFirst = true;
	const bool bFirstPopulation = bFirst;
	if(bFirst)
	{
		// do this only once
		bFirst = false;
		bInvalidated = true;
		check(IsInGameThread());
		FEngineShowFlags::OnCustomShowFlagRegistered.AddLambda([&]() {
			check(IsInGameThread());
			bInvalidated = true;
		});
	}

	if (bInvalidated)
	{
		bInvalidated = false;

		// FEngineShowFlags
		{
			TMap<FString, FInputChord> EngineFlagsChords;

			EngineFlagsChords.Add("Navigation", FInputChord(EKeys::P) );
			EngineFlagsChords.Add("BSP", FInputChord() );
			EngineFlagsChords.Add("Collision", FInputChord(EKeys::C, EModifierKey::Alt) );
			EngineFlagsChords.Add("Fog", FInputChord(EKeys::F, EModifierKey::Alt ) );
			EngineFlagsChords.Add("LightRadius", FInputChord(EKeys::R, EModifierKey::Alt) );
			EngineFlagsChords.Add("StaticMeshes", FInputChord() );
			EngineFlagsChords.Add("Landscape", FInputChord(EKeys::L, EModifierKey::Alt) );
			EngineFlagsChords.Add("Volumes", FInputChord(EKeys::O, EModifierKey::Alt) );
			EngineFlagsChords.Add("Cameras", FInputChord() );
			EngineFlagsChords.Add("Grid", FInputChord(EKeys::G, EModifierKey::Alt | EModifierKey::Shift) );
			EngineFlagsChords.Add("MeshEdges", FInputChord(EKeys::Nine, EModifierKey::Alt) );

			struct FIterSink
			{
				FIterSink(TArray<FShowFlagData>& InShowFlagData, const TMap<FString, FInputChord>& InChordsMap)
					: ShowFlagData(InShowFlagData), ChordsMap(InChordsMap)
				{
					for (const FShowFlagData& Data : ShowFlagData)
					{
						SeenIndices.Add(Data.EngineShowFlagIndex);
					}
				}

				bool HandleShowFlag(uint32 InIndex, const FString& InName)
				{
					// Skip flags that an earlier call added
					if (SeenIndices.Contains(InIndex))
					{
						return true;
					}

					EShowFlagGroup Group = FEngineShowFlags::FindShowFlagGroup(*InName);
					if( Group != SFG_Hidden && Group != SFG_Transient )
					{
						FText FlagDisplayName;
						FEngineShowFlags::FindShowFlagDisplayName(InName, FlagDisplayName);

						const FInputChord* Chord = ChordsMap.Find(InName);
						if (Chord != NULL)
						{
							ShowFlagData.Add( FShowFlagData( InName, FlagDisplayName, InIndex, Group, *Chord ) );
						}
						else
						{
							ShowFlagData.Add( FShowFlagData( InName, FlagDisplayName, InIndex, Group ) );
						}
					}
					return true;
				}

				bool OnEngineShowFlag(uint32 InIndex, const FString& InName)
				{
					return HandleShowFlag(InIndex, InName);
				}

				bool OnCustomShowFlag(uint32 InIndex, const FString& InName)
				{
					return HandleShowFlag(InIndex, InName);
				}

				TArray<FShowFlagData>& ShowFlagData;
				const TMap<FString, FInputChord>& ChordsMap;
				TSet<uint32> SeenIndices;
			};

			FIterSink Sink(OutShowFlags, EngineFlagsChords);

			FEngineShowFlags::IterateAllFlags(Sink);
		}

		// Sort the show flags
		struct FShowFlagSorter
		{
			FORCEINLINE bool operator()( const FShowFlagData& A, const FShowFlagData& B ) const
			{
				if (A.Group != B.Group)
				{
					// first sort by group
					return A.Group < B.Group;
				}
				else if (ShouldFlagsInGroupKeepDeclarationOrder(A.Group))
				{
					// if group wants to keep declaration order do that
					return A.EngineShowFlagIndex < B.EngineShowFlagIndex;
				}
				else
				{
					// otherwise sort alphabetically by display name
					return A.DisplayName.ToString() < B.DisplayName.ToString();
				}
			}
		};

		// Sort only on the first call. FShowFlagFilter and FShowFlagMenuCommands store indices into this array
		if (bFirstPopulation)
		{
			OutShowFlags.Sort(FShowFlagSorter());
		}
	}

	return OutShowFlags;
}
