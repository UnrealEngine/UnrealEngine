// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "GroomAsset.h"
#include "GroomGolden.h"
#include "GroomTestUtils.h"
#include "Algo/AllOf.h"
#include "Misc/ScopedCVar.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UE::Groom::Test
{
	namespace DDCKey
	{
		/** Scalar UPROPERTY reached by reflection from the asset; Path is stable across runs, e.g. "HairGroupsLOD[0].LODs[1].ScreenSize". */
		struct FSweptField
		{
			FString Path;
			FProperty* Property = nullptr;
			void* Value = nullptr;
		};

		/** Nested struct array whose length is perturbed (e.g. LODs). Top-level group arrays are not: they must match the group count. */
		struct FSweptArray
		{
			FString Path;
			const FArrayProperty* Property = nullptr;
			void* Value = nullptr;
		};

		/** Scalars are perturbed; every other leaf (names, objects, maps, scalar arrays, empty struct arrays) is listed so it gets a reason. */
		struct FSweep
		{
			TArray<FSweptField> Fields;
			TArray<FSweptArray> Arrays;
			TArray<FString> Unswept;
		};

		static bool IsScalar(const FProperty* Property)
		{
			return Property->IsA<FBoolProperty>() || Property->IsA<FNumericProperty>() || Property->IsA<FEnumProperty>();
		}

		static void CollectFields(const FString& Path, const UStruct* Struct, void* Container, FSweep& Out, EFieldIteratorFlags::SuperClassFlags Super = EFieldIteratorFlags::IncludeSuper)
		{
			for (TFieldIterator<FProperty> It(Struct, Super); It; ++It)
			{
				FProperty* Property = *It;
				if (Property->HasAnyPropertyFlags(CPF_Deprecated | CPF_Transient) || Property->GetName().EndsWith(TEXT("_DEPRECATED")))
				{
					continue;
				}
				const FString FieldPath = Path.IsEmpty() ? Property->GetName() : Path + TEXT(".") + Property->GetName();
				void* Value = Property->ContainerPtrToValuePtr<void>(Container);
				const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property);
				const FStructProperty* Inner = ArrayProperty ? CastField<FStructProperty>(ArrayProperty->Inner) : nullptr;
				if (Property->ArrayDim != 1)
				{
					Out.Unswept.Add(FieldPath);
				}
				else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
				{
					CollectFields(FieldPath, StructProperty->Struct, Value, Out);
				}
				else if (Inner && FScriptArrayHelper(ArrayProperty, Value).Num() > 0)
				{
					FScriptArrayHelper Array(ArrayProperty, Value);
					for (int32 Index = 0; Index < Array.Num(); ++Index)
					{
						CollectFields(FString::Printf(TEXT("%s[%d]"), *FieldPath, Index), Inner->Struct, Array.GetRawPtr(Index), Out);
					}
					if (!Path.IsEmpty())
					{
						Out.Arrays.Add({ FieldPath, ArrayProperty, Value });
					}
				}
				else if (IsScalar(Property))
				{
					Out.Fields.Add({ FieldPath, Property, Value });
				}
				else
				{
					Out.Unswept.Add(FieldPath);
				}
			}
		}

		/** Asset-declared fields only: UObject/UStreamableRenderAsset state is not groom build input. */
		static FSweep CollectAssetFields(UGroomAsset& Groom)
		{
			FSweep Out;
			CollectFields(FString(), UGroomAsset::StaticClass(), &Groom, Out, EFieldIteratorFlags::ExcludeSuper);
			// Perturbing it would read the Edit description, which the fixtures do not have
			Out.Fields.RemoveAll([](const FSweptField& Field) { return Field.Path == TEXT("HairDescriptionType"); });
			Out.Unswept.Add(TEXT("HairDescriptionType"));
			return Out;
		}

		static double GetMetaDouble(const FProperty* Property, const TCHAR* Key, double Default)
		{
			const FString& Text = Property->GetMetaData(Key);
			return Text.IsEmpty() ? Default : FCString::Atod(*Text);
		}

		/**
		 * Sets variant Variant of the value (from the base value): flipped bool, each other visible enum entry, number halved/doubled
		 * inside ClampMin/ClampMax. False once Variant runs past the variants; a variant equal to the base value is skipped by the caller.
		 */
		static bool Perturb(const FSweptField& Field,const TConstArrayView<uint8> Base, int32 Variant)
		{
			if (const FBoolProperty* Bool = CastField<FBoolProperty>(Field.Property))
			{
				Bool->SetPropertyValue(Field.Value, !Bool->GetPropertyValue(Base.GetData()));
				return Variant == 0;
			}

			const UEnum* Enum = nullptr;
			const FNumericProperty* Numeric = CastField<FNumericProperty>(Field.Property);
			if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Field.Property))
			{
				Enum = EnumProperty->GetEnum();
				Numeric = EnumProperty->GetUnderlyingProperty();
			}
			else if (const FByteProperty* Byte = CastField<FByteProperty>(Field.Property))
			{
				Enum = Byte->Enum;
			}
			if (!Numeric)
			{
				return false;
			}
			if (Enum)
			{
				// Hidden entries (e.g. EHairInterpolationQuality::Unknown) are not user-reachable and may alias a visible one
				TArray<int64, TInlineAllocator<16>> Values;
				for (int32 Index = 0; Index < Enum->NumEnums() - (Enum->ContainsExistingMax() ? 1 : 0); ++Index)
				{
					if (!Enum->HasMetaData(TEXT("Hidden"), Index))
					{
						Values.Add(Enum->GetValueByIndex(Index));
					}
				}
				if (!Values.IsValidIndex(Variant))
				{
					return false;
				}
				Numeric->SetIntPropertyValue(Field.Value, Values[Variant]);
				return true;
			}
			if (Variant > 1)
			{
				return false;
			}

			const double Min = GetMetaDouble(Field.Property, TEXT("ClampMin"), Numeric->IsFloatingPoint() || Numeric->CanHoldValue(-1) ? -1e6 : 0.0);
			const double Max = GetMetaDouble(Field.Property, TEXT("ClampMax"), 1e6);
			if (Numeric->IsFloatingPoint())
			{
				const double Value = Numeric->GetFloatingPointPropertyValue(Base.GetData());
				const double Changed = Value == 0.0 ? (Variant == 0 ? 0.5 : -0.5) : (Variant == 0 ? Value * 0.5 : Value * 2.0);
				Numeric->SetFloatingPointPropertyValue(Field.Value, FMath::Clamp(Changed, Min, Max));
				return true;
			}
			const int64 Value = Numeric->GetSignedIntPropertyValue(Base.GetData());
			Numeric->SetIntPropertyValue(Field.Value, int64(FMath::Clamp(double(Variant == 0 ? Value + 1 : Value - 1), Min, Max)));
			return true;
		}

		/** Restores the field's bytes on scope exit; scalars only, so a byte copy is exact. */
		struct FRestore
		{
			const FSweptField& Field;
			TArray<uint8, TInlineAllocator<16>> Saved;

			explicit FRestore(const FSweptField& InField) : Field(InField)
			{
				Saved.SetNumUninitialized(Field.Property->GetElementSize());
				FMemory::Memcpy(Saved.GetData(), Field.Value, Saved.Num());
			}
			~FRestore()
			{
				FMemory::Memcpy(Field.Value, Saved.GetData(), Saved.Num());
			}
		};

		/** Copies the whole array; Restore puts it back (between variants and on scope exit). */
		struct FArrayRestore
		{
			const FSweptArray& Array;
			void* Saved = nullptr;

			explicit FArrayRestore(const FSweptArray& InArray) : Array(InArray)
			{
				Saved = FMemory::Malloc(Array.Property->GetSize(), Array.Property->GetMinAlignment());
				Array.Property->InitializeValue(Saved);
				Array.Property->CopyCompleteValue(Saved, Array.Value);
			}
			void Restore() const
			{
				Array.Property->CopyCompleteValue(Array.Value, Saved);
			}
			~FArrayRestore()
			{
				Restore();
				Array.Property->DestroyValue(Saved);
				FMemory::Free(Saved);
			}
		};

		/** From the base array: variant 0 drops the last element, variant 1 appends a copy of it. False once Variant runs past them. */
		static bool ResizeArray(const FSweptArray& Array, int32 Variant)
		{
			FScriptArrayHelper Helper(Array.Property, Array.Value);
			if (Variant == 0)
			{
				if (Helper.Num() > 1)
				{
					Helper.RemoveValues(Helper.Num() - 1);
				}
				return true;
			}
			if (Variant == 1)
			{
				const int32 Added = Helper.AddValue();
				Array.Property->Inner->CopyCompleteValue(Helper.GetRawPtr(Added), Helper.GetRawPtr(Added - 1));
				return true;
			}
			return false;
		}

		/** "HairGroupsLOD[0].LODs[1].ScreenSize" -> "HairGroupsLOD.LODs.ScreenSize": classification is per field, not per element. */
		static FString StripIndices(const FString& Path)
		{
			FString Out;
			Out.Reserve(Path.Len());
			int32 Depth = 0;
			for (TCHAR Char : Path)
			{
				Depth += Char == TEXT('[') ? 1 : (Char == TEXT(']') ? -1 : 0);
				if (Depth == 0 && Char != TEXT(']'))
				{
					Out.AppendChar(Char);
				}
			}
			return Out;
		}

		struct FFieldResult
		{
			bool bPerturbed = false;
			bool bOutputChanged = false;
			bool bKeyChanged = false;
		};

		/** In the strands key without changing the strands data. Path (indices stripped) -> why it is keyed anyway. */
		static const TMap<FString, const TCHAR*>& GetKeyOnlyFields()
		{
			static const TMap<FString, const TCHAR*> Fields =
			{
				{ TEXT("HairGroupsLOD.LODs.GeometryType"), TEXT("the strands key prefixes the cards key; selects which LODs build cards/meshes") },
				{ TEXT("HairGroupsLOD.LODs.BindingType"), TEXT("read at binding/runtime only: needless strands rebuild, kept for key stability") },
			};
			return Fields;
		}

		/** Not in the key and not strands build input. Path prefix (indices stripped) -> why. */
		static const TMap<FString, const TCHAR*>& GetNeutralPrefixes()
		{
			static const TMap<FString, const TCHAR*> Prefixes =
			{
				{ TEXT("HairGroupsPhysics."), TEXT("runtime simulation parameters; the build reads only bEnableDeformation and EnableSimulation, both keyed") },
				{ TEXT("HairGroupsRendering."), TEXT("runtime rendering parameters") },
				{ TEXT("HairGroupsInfo."), TEXT("counts written by the build, plus the runtime visibility toggle") },
				{ TEXT("HairGroupsLOD.AutoLODBias"), TEXT("runtime LOD selection") },
				{ TEXT("AutoLODBias"), TEXT("runtime LOD selection") },
				{ TEXT("LODMode"), TEXT("runtime LOD selection") },
				{ TEXT("HairInterpolationType"), TEXT("runtime interpolation mode") },
				{ TEXT("MinLOD."), TEXT("cook-time stripping, applied after the DDC build") },
				{ TEXT("DisableBelowMinLodStripping."), TEXT("cook-time stripping, applied after the DDC build") },
			};
			return Prefixes;
		}

		/** Not perturbed by the sweep (see FSweep). Path prefix (indices stripped) -> why that is acceptable. */
		static const TMap<FString, const TCHAR*>& GetUnsweptPrefixes()
		{
			static const TMap<FString, const TCHAR*> Prefixes =
			{
				{ TEXT("HairDescriptionType"), TEXT("selects the hair description, keyed through its id") },
				{ TEXT("DataflowSettings."), TEXT("the Dataflow graph writes the Edit hair description, keyed through its id") },
				{ TEXT("HairGroupsInfo."), TEXT("names and LOD infos written by the build") },
				{ TEXT("HairGroupsRendering."), TEXT("materials and slot names: rendering only") },
				{ TEXT("HairGroupsPhysics."), TEXT("Niagara system and curve assets: runtime simulation only") },
				{ TEXT("HairGroupsCards"), TEXT("cards have their own key (GetDerivedDataKeyForCards), tested with the cards suite") },
				{ TEXT("HairGroupsMeshes"), TEXT("meshes have their own key (GetDerivedDataKeyForMeshes), tested with the meshes suite") },
				{ TEXT("HairGroupsMaterials"), TEXT("rendering only") },
				{ TEXT("RiggedSkeletalMesh"), TEXT("built from the groom (FGroomDeformerBuilder) for runtime deformation") },
				{ TEXT("DeformedGroupSections"), TEXT("runtime deformer sections") },
				{ TEXT("EffectiveLODBias"), TEXT("derived at cook from MinLOD stripping") },
				{ TEXT("MinLOD."), TEXT("cook-time stripping, applied after the DDC build") },
				{ TEXT("DisableBelowMinLodStripping."), TEXT("cook-time stripping, applied after the DDC build") },
				{ TEXT("ThumbnailInfo"), TEXT("editor thumbnail") },
				{ TEXT("AssetImportData"), TEXT("import source paths; reimport rewrites the hair description") },
				{ TEXT("AssetUserData"), TEXT("user metadata") },
			};
			return Prefixes;
		}

		static bool HasPrefix(const TMap<FString, const TCHAR*>& Prefixes, const FString& Path)
		{
			for (const TPair<FString, const TCHAR*>& Prefix : Prefixes)
			{
				if (Path.StartsWith(Prefix.Key))
				{
					return true;
				}
			}
			return false;
		}
	}

	/**
	 * Each group's strands DDC key (UGroomAsset::GetDerivedDataKeyForStrands) must change whenever the data stored under it changes:
	 * checked per field, variant, fixture and group. Each field must also be classified; key-only is judged per field over all of
	 * them, so a field keyed for one mode (e.g. guide density) may rebuild needlessly in another.
	 */
	TEST_CLASS_WITH_FLAGS(DDC, "Editor.Groom", GroomTestFlags)
	{
		struct FGroupBuild
		{
			FString Key;
			FString Output;
			bool bBuilt = false;

			bool operator==(const FGroupBuild& Other) const
			{
				return Key == Other.Key && Output == Other.Output && bBuilt == Other.bBuilt;
			}
		};

		static void SnapshotGroups(UGroomAsset& Groom, TArray<FGroupBuild>& Out)
		{
			Out.SetNum(Groom.GetNumHairGroups());
			for (int32 GroupIndex = 0; GroupIndex < Out.Num(); ++GroupIndex)
			{
				Out[GroupIndex].Key = Groom.GetDerivedDataKeyForStrands(GroupIndex);
				Out[GroupIndex].bBuilt = FingerprintStrandsBuild(Groom, GroupIndex, Out[GroupIndex].Output);
			}
		}

		/** Base settings the sweep perturbs from: conditional fields (rigged counts, guide density) only reach the output under their mode. */
		static UGroomAsset* CreateFixture(const TCHAR* FileName, EGroomGuideType GuideType, bool bInterpolation)
		{
			return CreateGroomAsset(LoadTestAbc(FileName), [GuideType, bInterpolation](UGroomAsset& Groom)
			{
				for (FHairGroupsInterpolation& Settings : Groom.GetHairGroupsInterpolation())
				{
					Settings.InterpolationSettings.GuideType = GuideType;
					Settings.InterpolationSettings.HairToGuideDensity = 0.1f;
					// clump_single has 3 imported guides; rigged guides are picked among them
					Settings.InterpolationSettings.RiggedGuideNumCurves = 2;
					Settings.InterpolationSettings.RiggedGuideNumPoints = 4;
				}
				for (FHairGroupsLOD& GroupLOD : Groom.GetHairGroupsLOD())
				{
					GroupLOD.LODs.SetNum(2);
					GroupLOD.LODs[1].CurveDecimation = 0.5f;
					// Low enough that AngularThreshold, not the vertex budget, stops LOD decimation
					GroupLOD.LODs[1].VertexDecimation = 0.1f;
					GroupLOD.LODs[1].ScreenSize = 0.5f;
					for (FHairLODSettings& LOD : GroupLOD.LODs)
					{
						LOD.GlobalInterpolation = bInterpolation ? EGroomOverrideType::Enable : EGroomOverrideType::Auto;
					}
				}
			});
		}

		TEST_METHOD(StrandsKeyCompleteness)
		{
			using namespace DDCKey;

			struct FFixture
			{
				const TCHAR* Name;
				const TCHAR* FileName;
				EGroomGuideType GuideType;
				bool bInterpolation;
			};
			const FFixture Fixtures[] =
			{
				{ TEXT("Imported"), TEXT("clump_single.abc"), EGroomGuideType::Imported, true },
				{ TEXT("Generated"), TEXT("clump_single.abc"), EGroomGuideType::Generated, true },
				{ TEXT("Rigged"), TEXT("clump_single.abc"), EGroomGuideType::Rigged, true },
				{ TEXT("NoInterpolation"), TEXT("clump_single.abc"), EGroomGuideType::Imported, false },
				{ TEXT("Curved"), TEXT("curves_curved.abc"), EGroomGuideType::Generated, true },
				{ TEXT("Groups"), TEXT("SimpleGroupNamingTest.abc"), EGroomGuideType::Generated, true },
			};

			// Scalability cvars gate simulation, hence whether interpolation is built: pin them so the result is project independent
			const FScopedCVar<int32> Simulation(TEXT("r.HairStrands.Simulation"), 1, CVarTag);
			const FScopedCVar<int32> MaxSimulatedLOD(TEXT("r.HairStrands.MaxSimulatedLOD"), -1, CVarTag);
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Simulation"), 1) && HasCVarValue(TEXT("r.HairStrands.MaxSimulatedLOD"), -1), TEXT("Simulation cvars pinned")));

			TMap<FString, FFieldResult> Results;
			TSet<FString> Unswept;
			for (const FFixture& Fixture : Fixtures)
			{
				const TStrongObjectPtr<UGroomAsset> Groom(CreateFixture(Fixture.FileName, Fixture.GuideType, Fixture.bInterpolation));
				ASSERT_THAT(IsNotNull(Groom.Get(), FString::Printf(TEXT("%s groom built"), Fixture.Name)));
				TArray<FGroupBuild> Base;
				TArray<FGroupBuild> Repeat;
				SnapshotGroups(*Groom, Base);
				SnapshotGroups(*Groom, Repeat);
				ASSERT_THAT(IsTrue(Base.Num() > 0 && Algo::AllOf(Base, [](const FGroupBuild& Group) { return Group.bBuilt; }), FString::Printf(TEXT("%s in-memory build"), Fixture.Name)));
				ASSERT_THAT(IsTrue(Repeat == Base, FString::Printf(TEXT("%s build is deterministic"), Fixture.Name)));

				// Per group, every key seen in this fixture -> its output: one key holding two outputs is a collision, even between two variants
				TArray<TMap<FString, FString>> Seen;
				Seen.SetNum(Base.Num());
				for (int32 GroupIndex = 0; GroupIndex < Base.Num(); ++GroupIndex)
				{
					Seen[GroupIndex].Add(Base[GroupIndex].Key, Base[GroupIndex].Output);
				}
				auto Evaluate = [this, &Groom, &Base, &Repeat, &Seen, &Fixture](const FString& Path, FFieldResult& Result)
				{
					Result.bPerturbed = true;
					SnapshotGroups(*Groom, Repeat);
					// Every group: a key that reads another group's settings, or misses its own, shows up off group 0
					for (int32 GroupIndex = 0; GroupIndex < Base.Num(); ++GroupIndex)
					{
						const FGroupBuild& Build = Repeat[GroupIndex];
						const bool bKeyChanged = Build.Key != Base[GroupIndex].Key;
						// A setting the builder rejects (e.g. invalid rigging) cannot reach the DDC either
						const bool bOutputChanged = Build.bBuilt && Build.Output != Base[GroupIndex].Output;
						Result.bKeyChanged |= bKeyChanged;
						Result.bOutputChanged |= bOutputChanged;
						const FString* SeenOutput = Build.bBuilt ? Seen[GroupIndex].Find(Build.Key) : nullptr;
						if (SeenOutput && *SeenOutput != Build.Output)
						{
							AddError(FString::Printf(TEXT("%s group %d: %s builds different data under an already used DDC key (stale DDC data after this edit)"), Fixture.Name, GroupIndex, *Path));
						}
						else if (Build.bBuilt)
						{
							Seen[GroupIndex].Add(Build.Key, Build.Output);
						}
					}
				};

				const FSweep Sweep = CollectAssetFields(*Groom);
				for (const FString& Path : Sweep.Unswept)
				{
					Unswept.Add(StripIndices(Path));
				}
				for (const FSweptField& Field : Sweep.Fields)
				{
					FFieldResult& Result = Results.FindOrAdd(StripIndices(Field.Path));
					const FRestore Restore(Field);
					for (int32 Variant = 0; Perturb(Field, Restore.Saved, Variant); ++Variant)
					{
						if (FMemory::Memcmp(Field.Value, Restore.Saved.GetData(), Restore.Saved.Num()) != 0)
						{
							Evaluate(Field.Path, Result);
						}
					}
				}
				// After the scalars: resizing reallocates the elements their FSweptField pointers point into
				for (const FSweptArray& Array : Sweep.Arrays)
				{
					FFieldResult& Result = Results.FindOrAdd(StripIndices(Array.Path) + TEXT(".Num"));
					const FArrayRestore Restore(Array);
					const int32 BaseNum = FScriptArrayHelper(Array.Property, Array.Value).Num();
					for (int32 Variant = 0; ResizeArray(Array, Variant); ++Variant)
					{
						if (FScriptArrayHelper(Array.Property, Array.Value).Num() != BaseNum)
						{
							Evaluate(Array.Path + TEXT(".Num"), Result);
						}
						Restore.Restore();
					}
				}
			}

			// Every field needs a DDC decision: a new UPROPERTY fails here until it is keyed, or listed with a reason
			const TMap<FString, const TCHAR*>& KeyOnlyFields = GetKeyOnlyFields();
			int32 NumKeyed = 0;
			for (const TPair<FString, FFieldResult>& Pair : Results)
			{
				const FFieldResult& Result = Pair.Value;
				// No variant differed from the base value (e.g. single-value enum, clamp range of one value): classified like the unswept
				if (!Result.bPerturbed)
				{
					Unswept.Add(Pair.Key);
					continue;
				}
				if (Result.bOutputChanged)
				{
					++NumKeyed;
					if (KeyOnlyFields.Contains(Pair.Key))
					{
						AddError(FString::Printf(TEXT("%s changes the strands build: remove it from KeyOnlyFields"), *Pair.Key));
					}
				}
				else if (Result.bKeyChanged && !KeyOnlyFields.Contains(Pair.Key))
				{
					AddError(FString::Printf(TEXT("%s changes the strands key but no fixture output (needless rebuild, or a fixture gap): add it to KeyOnlyFields with why, or a fixture that exercises it"), *Pair.Key));
				}
				else if (!Result.bKeyChanged && !HasPrefix(GetNeutralPrefixes(), Pair.Key))
				{
					AddError(FString::Printf(TEXT("%s is neither keyed nor classified: add it to the key if it feeds the build, else to NeutralPrefixes with why"), *Pair.Key));
				}
			}
			for (const TPair<FString, const TCHAR*>& Field : KeyOnlyFields)
			{
				const FFieldResult* Result = Results.Find(Field.Key);
				if (!Result || !Result->bPerturbed)
				{
					AddError(FString::Printf(TEXT("KeyOnlyFields entry %s no longer exists or cannot be changed"), *Field.Key));
				}
			}
			for (const FString& Path : Unswept)
			{
				if (!HasPrefix(GetUnsweptPrefixes(), Path))
				{
					AddError(FString::Printf(TEXT("%s cannot be perturbed by the sweep (not a scalar, or an empty array in every fixture): add it to UnsweptPrefixes with why it cannot feed the strands build"), *Path));
				}
			}
			AddInfo(FString::Printf(TEXT("%d fields swept, %d feed the strands build, %d unswept"), Results.Num(), NumKeyed, Unswept.Num()));
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
