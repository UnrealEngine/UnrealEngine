// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraLightRendererProperties.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraSpriteRendererProperties.h"
#include "RenderingThread.h"
#include "Tests/NiagaraRendererTestUtils.h"
#include "UObject/Package.h"

namespace NiagaraRendererLayoutTestLocal
{
	using NiagaraRendererTestUtils::FTestParticleData;

	// Data set names of the default particle bindings ("Particles.<Name>" in the parameter map).
	static const FName AttrNameAge(TEXT("Age"));
	static const FName AttrNamePosition(TEXT("Position"));
	static const FName AttrNameColor(TEXT("Color"));
	static const FName AttrNameSpriteSize(TEXT("SpriteSize"));
	static const FName AttrNameUniqueID(TEXT("UniqueID"));
	static const FName AttrNameVelocity(TEXT("Velocity"));
	static const FName AttrNameNormalizedAge(TEXT("NormalizedAge"));
	static const FName AttrNameVisibilityTag(TEXT("VisibilityTag"));
	static const FName AttrNameScale(TEXT("Scale"));
	static const FName AttrNameRibbonWidth(TEXT("RibbonWidth"));
	static const FName AttrNameLightRadius(TEXT("LightRadius"));
	static const FName AttrNameSpriteRotation(TEXT("SpriteRotation"));

	/**
	 * Float, half and int32 attributes interleaved so that every type's component start differs from the
	 * variable's index and from the other types' starts. SpriteRotation is deliberately absent.
	 */
	static TArray<FNiagaraVariableBase> MakeVariables()
	{
		return {
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AttrNameAge),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), AttrNameUniqueID),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), AttrNamePosition),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetHalfVec4Def(), AttrNameColor),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec2Def(), AttrNameSpriteSize),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetHalfVec3Def(), AttrNameVelocity),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), AttrNameVisibilityTag),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AttrNameNormalizedAge),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), AttrNameScale),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetHalfDef(), AttrNameRibbonWidth),
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AttrNameLightRadius),
		};
	}

	// Component starts and counts of the fixture, worked out by hand from MakeVariables():
	// floats: Age 0, Position 1-3, SpriteSize 4-5, NormalizedAge 6, Scale 7-9, LightRadius 10.
	// halves: Color 0-3, Velocity 4-6, RibbonWidth 7. int32: UniqueID 0, VisibilityTag 1.
	struct FExpectedSlot
	{
		int32 DatasetOffset;
		int32 NumComponents;
		bool bHalf;
	};
	static constexpr FExpectedSlot ExpectedAge = { 0, 1, false };
	static constexpr FExpectedSlot ExpectedPosition = { 1, 3, false };
	static constexpr FExpectedSlot ExpectedSpriteSize = { 4, 2, false };
	static constexpr FExpectedSlot ExpectedNormalizedAge = { 6, 1, false };
	static constexpr FExpectedSlot ExpectedScale = { 7, 3, false };
	static constexpr FExpectedSlot ExpectedColor = { 0, 4, true };
	static constexpr FExpectedSlot ExpectedVelocity = { 4, 3, true };
	static constexpr FExpectedSlot ExpectedRibbonWidth = { 7, 1, true };
}

BEGIN_DEFINE_SPEC(FNiagaraRendererLayoutSpec, "Niagara.Runtime.Renderers.Layout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	FNiagaraDataSetCompiledData CompiledData;

	void TestSlot(const FString& What, const FNiagaraRendererVariableInfo& Info, const NiagaraRendererLayoutTestLocal::FExpectedSlot& Expected)
	{
		TestEqual(What + TEXT(": data set offset"), Info.GetRawDatasetOffset(), Expected.DatasetOffset);
		TestEqual(What + TEXT(": component count"), Info.GetNumComponents(), Expected.NumComponents);
		TestEqual(What + TEXT(": half flag"), Info.IsHalfType(), Expected.bHalf);
		const int32 ExpectedEncoded = Expected.DatasetOffset | (Expected.bHalf ? (1 << 31) : 0);
		TestEqual(What + TEXT(": encoded offset carries the half flag in bit 31"), Info.GetEncodedDatasetOffset(), ExpectedEncoded);
	}

	void TestInvalidSlot(const FString& What, const FNiagaraRendererVariableInfo& Info)
	{
		TestEqual(What + TEXT(": unbound slot has no data set offset"), Info.GetRawDatasetOffset(), int32(INDEX_NONE));
		TestEqual(What + TEXT(": unbound slot has no GPU offset"), Info.GetRawGPUOffset(), int32(INDEX_NONE));
		TestEqual(What + TEXT(": unbound slot has no components"), Info.GetNumComponents(), 0);
	}

	template<typename TProperties>
	TProperties* NewTransientProperties()
	{
		TProperties* Properties = NewObject<TProperties>(GetTransientPackage(), NAME_None, RF_Transient);
		Properties->MotionVectorSetting = ENiagaraRendererMotionVectorSetting::Approximate;
		return Properties;
	}

	void TestDefaultBindingIsParticle(const TCHAR* What, const FNiagaraVariableAttributeBinding& Binding, FName ExpectedDataSetName)
	{
		TestTrue(FString::Printf(TEXT("%s: default binding reads a particle attribute"), What), Binding.IsParticleBinding());
		TestEqual(FString::Printf(TEXT("%s: default binding data set name"), What), Binding.GetDataSetBindableVariable().GetName(), ExpectedDataSetName);
	}
END_DEFINE_SPEC(FNiagaraRendererLayoutSpec)

void FNiagaraRendererLayoutSpec::Define()
{
	using namespace NiagaraRendererLayoutTestLocal;

	BeforeEach([this]()
	{
		CompiledData = NiagaraRendererTestUtils::MakeCompiledData(MakeVariables());
	});

	AfterEach([this]()
	{
		// Renderer properties hand their finalized layouts to the render thread; drain it so nothing refers to
		// test objects once they become garbage.
		FlushRenderingCommands();
		CompiledData.Empty();
	});

	Describe("FNiagaraRendererLayout::SetVariable", [this]()
	{
		It("maps a float attribute to its float component start and count", [this]()
		{
			FNiagaraRendererLayout Layout;
			Layout.Initialize(1);
			TestTrue(TEXT("SetVariable reports a bound float attribute"), Layout.SetVariable(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), AttrNamePosition), 0));
			TestSlot(TEXT("Position"), Layout.GetVFVariables_GameThread()[0], ExpectedPosition);
		});

		It("maps a half attribute to its half component start and flags it as half", [this]()
		{
			FNiagaraRendererLayout Layout;
			Layout.Initialize(2);
			TestTrue(TEXT("SetVariable reports a bound half attribute"), Layout.SetVariable(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), AttrNameColor), 0));
			Layout.SetVariable(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AttrNameRibbonWidth), 1);
			TestSlot(TEXT("Color (half)"), Layout.GetVFVariables_GameThread()[0], ExpectedColor);
			TestSlot(TEXT("RibbonWidth (half)"), Layout.GetVFVariables_GameThread()[1], ExpectedRibbonWidth);
		});

		It("leaves the slot invalid and reports failure when the attribute is missing", [this]()
		{
			FNiagaraRendererLayout Layout;
			Layout.Initialize(1);
			TestFalse(TEXT("SetVariable reports a missing attribute"), Layout.SetVariable(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AttrNameSpriteRotation), 0));
			TestInvalidSlot(TEXT("SpriteRotation"), Layout.GetVFVariables_GameThread()[0]);
			TestFalse(TEXT("SetVariable with no compiled data reports failure"), Layout.SetVariable(nullptr, FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), AttrNamePosition), 0));
		});

		It("packs CPU uploads without overlap and uploads a shared attribute once", [this]()
		{
			FNiagaraRendererLayout Layout;
			Layout.Initialize(5);
			Layout.SetVariable(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), AttrNamePosition), 0);
			Layout.SetVariable(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec2Def(), AttrNameSpriteSize), 1);
			Layout.SetVariable(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AttrNameNormalizedAge), 2);
			Layout.SetVariable(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AttrNameNormalizedAge), 3);
			Layout.SetVariable(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), AttrNameColor), 4);
			const TConstArrayView<FNiagaraRendererVariableInfo> Slots = Layout.GetVFVariables_GameThread();

			// Every uploaded float slot needs its own range in the packed upload buffer, inside the total uploaded size (3 + 2 + 1).
			TBitArray<> Used(false, 6);
			for (int32 SlotIndex : { 0, 1, 2 })
			{
				TestTrue(FString::Printf(TEXT("Slot %d is uploaded"), SlotIndex), Slots[SlotIndex].ShouldUpload());
				for (int32 Component = 0; Component < Slots[SlotIndex].GetNumComponents(); ++Component)
				{
					const int32 GPUComponent = Slots[SlotIndex].GetRawGPUOffset() + Component;
					if (TestTrue(FString::Printf(TEXT("Slot %d upload range lies inside the packed buffer"), SlotIndex), GPUComponent >= 0 && GPUComponent < Used.Num()))
					{
						TestFalse(FString::Printf(TEXT("Slot %d upload range does not overlap another slot"), SlotIndex), static_cast<bool>(Used[GPUComponent]));
						Used[GPUComponent] = true;
					}
				}
			}

			TestFalse(TEXT("A second slot bound to an already uploaded attribute is not uploaded again"), Slots[3].ShouldUpload());
			TestEqual(TEXT("A second slot bound to an already uploaded attribute reads the same GPU location"), Slots[3].GetRawGPUOffset(), Slots[2].GetRawGPUOffset());
			TestSlot(TEXT("Shared NormalizedAge"), Slots[3], ExpectedNormalizedAge);

			TestTrue(TEXT("The half slot is uploaded"), Slots[4].ShouldUpload());
			TestEqual(TEXT("Half uploads are packed in their own buffer, starting at zero"), Slots[4].GetRawGPUOffset(), 0);
		});

		It("uses the data set location as the GPU location for GPU simulations", [this]()
		{
			FNiagaraDataSetCompiledData GPUCompiledData = NiagaraRendererTestUtils::MakeCompiledData(MakeVariables(), ENiagaraSimTarget::GPUComputeSim);
			FNiagaraRendererLayout Layout;
			Layout.Initialize(2);
			Layout.SetVariable(&GPUCompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AttrNameNormalizedAge), 0);
			Layout.SetVariable(&GPUCompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), AttrNameVelocity), 1);
			const TConstArrayView<FNiagaraRendererVariableInfo> Slots = Layout.GetVFVariables_GameThread();
			TestEqual(TEXT("GPU sim float slot reads the simulation buffer at the attribute's component"), Slots[0].GetRawGPUOffset(), ExpectedNormalizedAge.DatasetOffset);
			TestEqual(TEXT("GPU sim half slot reads the simulation buffer at the attribute's component"), Slots[1].GetRawGPUOffset(), ExpectedVelocity.DatasetOffset);
			TestEqual(TEXT("GPU offset of a half slot carries the half flag"), Slots[1].GetGPUOffset(), ExpectedVelocity.DatasetOffset | (1 << 31));
		});
	});

	Describe("FNiagaraRendererVariableInfo from compiled data", [this]()
	{
		It("locates float and half attributes in their own component streams", [this]()
		{
			TestSlot(TEXT("Scale (float)"), FNiagaraRendererVariableInfo(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), AttrNameScale)), ExpectedScale);
			TestSlot(TEXT("Velocity (half)"), FNiagaraRendererVariableInfo(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), AttrNameVelocity)), ExpectedVelocity);
			TestInvalidSlot(TEXT("SpriteRotation (absent)"), FNiagaraRendererVariableInfo(&CompiledData, FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), AttrNameSpriteRotation)));
		});
	});

	Describe("CacheFromCompiledData", [this]()
	{
		It("binds the sprite renderer's default attributes, with and without the custom sort key", [this]()
		{
			UNiagaraSpriteRendererProperties* Properties = NewTransientProperties<UNiagaraSpriteRendererProperties>();
			TestDefaultBindingIsParticle(TEXT("Sprite Position"), Properties->PositionBinding, AttrNamePosition);
			TestDefaultBindingIsParticle(TEXT("Sprite CustomSorting"), Properties->CustomSortingBinding, AttrNameAge);
			Properties->CacheFromCompiledData(&CompiledData);

			const TConstArrayView<FNiagaraRendererVariableInfo> WithSort = Properties->RendererLayoutWithCustomSort.GetVFVariables_GameThread();
			const TConstArrayView<FNiagaraRendererVariableInfo> WithoutSort = Properties->RendererLayoutWithoutCustomSort.GetVFVariables_GameThread();
			if (TestTrue(TEXT("Sprite layouts have a slot for every default VF input"), WithSort.Num() >= ENiagaraSpriteVFLayout::Num_Default && WithoutSort.Num() >= ENiagaraSpriteVFLayout::Num_Default))
			{
				TestSlot(TEXT("Sprite Position"), WithSort[ENiagaraSpriteVFLayout::Position], ExpectedPosition);
				TestSlot(TEXT("Sprite Color"), WithSort[ENiagaraSpriteVFLayout::Color], ExpectedColor);
				TestSlot(TEXT("Sprite Velocity"), WithSort[ENiagaraSpriteVFLayout::Velocity], ExpectedVelocity);
				TestSlot(TEXT("Sprite Size"), WithSort[ENiagaraSpriteVFLayout::Size], ExpectedSpriteSize);
				TestSlot(TEXT("Sprite NormalizedAge"), WithSort[ENiagaraSpriteVFLayout::NormalizedAge], ExpectedNormalizedAge);
				TestSlot(TEXT("Sprite CustomSorting (with custom sort)"), WithSort[ENiagaraSpriteVFLayout::CustomSorting], ExpectedAge);
				TestInvalidSlot(TEXT("Sprite Rotation (attribute absent)"), WithSort[ENiagaraSpriteVFLayout::Rotation]);

				TestSlot(TEXT("Sprite Position (without custom sort)"), WithoutSort[ENiagaraSpriteVFLayout::Position], ExpectedPosition);
				TestSlot(TEXT("Sprite Size (without custom sort)"), WithoutSort[ENiagaraSpriteVFLayout::Size], ExpectedSpriteSize);
				TestInvalidSlot(TEXT("Sprite CustomSorting (without custom sort)"), WithoutSort[ENiagaraSpriteVFLayout::CustomSorting]);
			}
		});

		It("binds the mesh renderer's default attributes, with and without the custom sort key", [this]()
		{
			UNiagaraMeshRendererProperties* Properties = NewTransientProperties<UNiagaraMeshRendererProperties>();
			TestDefaultBindingIsParticle(TEXT("Mesh Scale"), Properties->ScaleBinding, AttrNameScale);
			Properties->CacheFromCompiledData(&CompiledData);

			const TConstArrayView<FNiagaraRendererVariableInfo> WithSort = Properties->RendererLayoutWithCustomSorting.GetVFVariables_GameThread();
			const TConstArrayView<FNiagaraRendererVariableInfo> WithoutSort = Properties->RendererLayoutWithoutCustomSorting.GetVFVariables_GameThread();
			if (TestTrue(TEXT("Mesh layouts have a slot for every default VF input"), WithSort.Num() >= ENiagaraMeshVFLayout::Num_Default && WithoutSort.Num() >= ENiagaraMeshVFLayout::Num_Default))
			{
				TestSlot(TEXT("Mesh Position"), WithSort[ENiagaraMeshVFLayout::Position], ExpectedPosition);
				TestSlot(TEXT("Mesh Color"), WithSort[ENiagaraMeshVFLayout::Color], ExpectedColor);
				TestSlot(TEXT("Mesh Velocity"), WithSort[ENiagaraMeshVFLayout::Velocity], ExpectedVelocity);
				TestSlot(TEXT("Mesh Scale"), WithSort[ENiagaraMeshVFLayout::Scale], ExpectedScale);
				TestSlot(TEXT("Mesh CustomSorting (with custom sort)"), WithSort[ENiagaraMeshVFLayout::CustomSorting], ExpectedAge);
				TestInvalidSlot(TEXT("Mesh Rotation (attribute absent)"), WithSort[ENiagaraMeshVFLayout::Rotation]);

				TestSlot(TEXT("Mesh Scale (without custom sort)"), WithoutSort[ENiagaraMeshVFLayout::Scale], ExpectedScale);
				TestInvalidSlot(TEXT("Mesh CustomSorting (without custom sort)"), WithoutSort[ENiagaraMeshVFLayout::CustomSorting]);
			}
		});

		It("binds the ribbon renderer's default attributes", [this]()
		{
			UNiagaraRibbonRendererProperties* Properties = NewTransientProperties<UNiagaraRibbonRendererProperties>();
			TestDefaultBindingIsParticle(TEXT("Ribbon Width"), Properties->RibbonWidthBinding, AttrNameRibbonWidth);
			Properties->CacheFromCompiledData(&CompiledData);

			const TConstArrayView<FNiagaraRendererVariableInfo> Slots = Properties->RendererLayout.GetVFVariables_GameThread();
			if (TestEqual(TEXT("Ribbon layout has a slot for every VF input"), Slots.Num(), int32(ENiagaraRibbonVFLayout::Num)))
			{
				TestSlot(TEXT("Ribbon Position"), Slots[ENiagaraRibbonVFLayout::Position], ExpectedPosition);
				TestSlot(TEXT("Ribbon Color"), Slots[ENiagaraRibbonVFLayout::Color], ExpectedColor);
				TestSlot(TEXT("Ribbon Velocity"), Slots[ENiagaraRibbonVFLayout::Velocity], ExpectedVelocity);
				TestSlot(TEXT("Ribbon Width"), Slots[ENiagaraRibbonVFLayout::Width], ExpectedRibbonWidth);
				TestSlot(TEXT("Ribbon NormalizedAge"), Slots[ENiagaraRibbonVFLayout::NormalizedAge], ExpectedNormalizedAge);
				TestInvalidSlot(TEXT("Ribbon Twist (attribute absent)"), Slots[ENiagaraRibbonVFLayout::Twist]);
			}
		});

		It("binds the light renderer's accessors so they read each attribute's values", [this]()
		{
			const TArray<FNiagaraVariableBase> Variables = MakeVariables();
			NiagaraRendererTestUtils::FTestParticleData Particles(Variables, 2);
			for (int32 i = 0; i < 2; ++i)
			{
				const float Base = 10.0f * float(i + 1);
				Particles.SetFloat(AttrNameAge, 0, i, -1.0f);
				for (int32 Component = 0; Component < 3; ++Component)
				{
					Particles.SetFloat(AttrNamePosition, Component, i, Base + float(Component));
					Particles.SetFloat(AttrNameScale, Component, i, -2.0f);
				}
				for (int32 Component = 0; Component < 4; ++Component)
				{
					Particles.SetHalf(AttrNameColor, Component, i, 0.25f * float(Component + i));
				}
				Particles.SetFloat(AttrNameLightRadius, 0, i, Base + 5.0f);
				Particles.SetFloat(AttrNameNormalizedAge, 0, i, -3.0f);
				Particles.SetInt32(AttrNameUniqueID, 0, i, 100 + i);
				Particles.SetInt32(AttrNameVisibilityTag, 0, i, 7 + i);
			}

			UNiagaraLightRendererProperties* Properties = NewTransientProperties<UNiagaraLightRendererProperties>();
			TestDefaultBindingIsParticle(TEXT("Light Radius"), Properties->RadiusBinding, AttrNameLightRadius);
			Properties->CacheFromCompiledData(&Particles.GetCompiledData());

			const FNiagaraDataBuffer* Buffer = &Particles.GetBuffer();
			const auto PositionReader = Properties->PositionDataSetAccessor.GetReader(Buffer);
			const auto ColorReader = Properties->ColorDataSetAccessor.GetReader(Buffer);
			const auto RadiusReader = Properties->RadiusDataSetAccessor.GetReader(Buffer);
			const auto VisTagReader = Properties->RendererVisibilityTagAccessor.GetReader(Buffer);
			bool bAllBound = TestTrue(TEXT("Light position accessor is bound"), Properties->PositionDataSetAccessor.IsValid());
			bAllBound &= TestTrue(TEXT("Light color accessor is bound to the half attribute"), Properties->ColorDataSetAccessor.IsValid());
			bAllBound &= TestTrue(TEXT("Light radius accessor is bound"), Properties->RadiusDataSetAccessor.IsValid());
			bAllBound &= TestTrue(TEXT("Light visibility tag accessor is bound to the int32 attribute"), Properties->RendererVisibilityTagAccessor.IsValid());
			TestFalse(TEXT("Light exponent accessor is unbound when the attribute is absent"), Properties->ExponentDataSetAccessor.IsValid());

			// Reading through an unbound accessor asserts, so values are only checked once every binding exists.
			for (int32 i = 0; bAllBound && i < 2; ++i)
			{
				const float Base = 10.0f * float(i + 1);
				TestTrue(FString::Printf(TEXT("Light position of particle %d reads the Position attribute"), i), FVector3f(PositionReader.Get(i)).Equals(FVector3f(Base, Base + 1.0f, Base + 2.0f), 0.0f));
				TestTrue(FString::Printf(TEXT("Light color of particle %d reads the half Color attribute"), i), ColorReader.Get(i).Equals(FLinearColor(0.25f * i, 0.25f * (1 + i), 0.25f * (2 + i), 0.25f * (3 + i)), 1.e-6f));
				TestEqual(FString::Printf(TEXT("Light radius of particle %d"), i), RadiusReader.Get(i), Base + 5.0f);
				TestEqual(FString::Printf(TEXT("Light visibility tag of particle %d"), i), VisTagReader.Get(i), 7 + i);
			}
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
