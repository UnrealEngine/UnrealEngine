// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "DNA3Asset.h"
#include "DNA3Image.h"
#include "RL5AnimInstance.h"
#include "RL5AnimNodeFixture.h"
#include "RL5AuthoredRig.h"
#include "RL5Configuration.h"
#include "RL5KeptAlive.h"
#include "RL5MeshMapping.h"
#include "RL5RigInstance.h"
#include "RL5RigLogic.h"
#include "RL5SharedRig.h"
#include "RL5StoredAsset.h"

#include "CoreMinimal.h"
#include "Animation/AnimCurveTypes.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#include <dna3/DNA.h>
#include <dna3/Fragment.h>
#include <dna3/LODSets.h>
#include <dna3/Views.h>
#include <dna3/types/Aliases.h>
#include <dna3algo/Validation.h>
#include <n2io/PersistentId.h>
#include <pma/ScopedPtr.h>
#include <riglogic5/riglogic/RigLogic.h>
#include <riglogic5/types/AddressSpace.h>

#include <type_traits>

// A mesh LOD and a rig LOD are two types, and neither converts to the other.
static_assert(!std::is_convertible_v<FRL5MeshLOD, FRL5RigLOD> && !std::is_convertible_v<FRL5RigLOD, FRL5MeshLOD>, "a mesh LOD and a rig LOD do not convert to each other");

namespace UE::RL5Module::LODSpanTests
{
	using namespace UE::RL5Module::Tests;

	// Two fragments of one DNA3 asset declaring different LOD counts. Fragment 0 is AuthorRig's rig declaring
	// four LODs, its objects at its LOD 0. Fragment 1 is the same rig named behind "short_", declaring two,
	// its objects at its chunk 1, whose set is its LODs 0 and 1, and at its chunk 0, of LOD 0 alone, one more
	// blend shape channel, on its first control,
	// paired with one more mesh. The semantic gate reports the two counts, DescriptorMismatch on numLODs,
	// and nothing else: an import refuses such a file, an asset holds the image by Import, which validates the
	// unit layout alone.
	struct FLODSpanRig
	{
		static constexpr uint32 NumLODs = 4;
		static constexpr uint32 NumShortLODs = 2;

		static FName FineMorphTargetCurve()
		{
			return TEXT("short_fine_mesh__short_fine");
		}

		TSharedPtr<FDNA3Image> Image;
		// Fragment 0's, fragment 1's.
		FAuthoredRig Rigs[2];
		n2io::PersistentId FineChannel;
		n2io::PersistentId FineMesh;
	};

	static FLODSpanRig AuthorLODSpanRig(FAutomationTestBase& Test)
	{
		FLODSpanRig Rig;
		auto Long = AuthorRigFragment(Rig.Rigs[0], 1u, 0u, FLODSpanRig::NumLODs, 0u, TEXT(""));
		auto Short = AuthorRigFragment(Rig.Rigs[1], 1u, 1u, FLODSpanRig::NumShortLODs, FLODSpanRig::NumShortLODs - 1u, TEXT("short_"));
		{
			auto Channels = Short->blendShapeChannels(0u);
			Channels.ids().resize(1u);
			Rig.FineChannel = Channels.ids()[0];
			SetText(Channels.names()[0], TEXT("short_fine"));
			Channels.controlIds()[0] = Rig.Rigs[1].ControlIds[0];
			auto Meshes = Short->meshes(0u);
			Meshes.ids().resize(1u);
			Rig.FineMesh = Meshes.ids()[0];
			SetText(Meshes.names()[0], TEXT("short_fine_mesh"));
			auto Pairs = Short->meshBlendShapeChannelMappings(0u).mappings();
			Pairs.resize(1u);
			Pairs[0] = dna3::MeshBlendShapeChannelMapping{Rig.FineMesh, Rig.FineChannel};
		}
		auto DNA = pma::makeScoped<dna3::DNA>(FDNA3ImageTestSeam::GetMemoryResources()->Get(EDNA3MemoryCategory::Scratch));
		if (!DNA->attach(std::move(Long)) || !DNA->attach(std::move(Short)))
		{
			Test.AddError(TEXT("an authored fragment does not attach"));
			return Rig;
		}
		const FKnownIssue TwoCounts = {dna3algo::IssueCode::DescriptorMismatch, "numLODs"};
		Rig.Image = ToImage(Test, *DNA, &TwoCounts);
		return Rig;
	}

	// The weight of Channel on one lane of Rig at LOD with every raw control at 1; negative where Rig refuses
	// the LOD or holds no such channel.
	static float WeightAt(const FRL5RigLogic& Rig, uint32 LOD, n2io::PersistentId Channel)
	{
		const TUniquePtr<FRL5RigInstance> Instance = FRL5RigInstance::Create(Rig, 1);
		const pma::ScopedPtr<rl5::Binding> Binding = pma::makeScoped<rl5::Binding>(FDNA3ImageTestSeam::GetMemoryResources()->Get(EDNA3MemoryCategory::Scratch));
		if (!Instance.IsValid() || !Instance->GetLibraryInstance().setLOD(0u, LOD)
			|| !Rig.GetLibraryRig().bind(Binding.get(), rl5::AddressSpace::BlendShapeWeight, rl5::ConstArrayView<n2io::PersistentId>(&Channel, 1)) || Binding->slots().size() != 1)
		{
			return -1.0f;
		}
		for (const n2io::PersistentId Control : Rig.GetLibraryRig().controls(rl5::ControlType::Raw))
		{
			Instance->GetLibraryInstance().setControl(0u, Control, 1.0f);
		}
		Rig.Evaluate(*Instance);
		return static_cast<const FRL5RigInstance&>(*Instance).GetValues(rl5::AddressSpace::BlendShapeWeight)[static_cast<int32>(rl5::address(Binding->slots()[0], 0, Instance->GetLibraryInstance().laneStride()))];
	}
}

// Fragments of one DNA3 asset declaring different LOD counts, through an asset. The asset takes the image
// and counts the LODs of the longer axis; its shared rig has that many, the largest count a fragment
// declares, and evaluates at each, bit for bit in every output space with every raw control at 1, as the
// library's own rig. At LODs 0 and 1, which both fragments declare, each is evaluated at that LOD of its
// own: the long fragment's objects, at its LOD 0, are driven at LOD 0 alone, the short one's of its LOD 1 at
// both, the one of its LOD 0 at LOD 0 alone. At LODs 2 and 3, which the long fragment alone declares, the
// short one is evaluated at its last LOD, 1: the rig computes there what it computes at LOD 1.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5AFragmentDeclaringFewerLODsThanTheRigIsEvaluatedAtItsLast,
	"RigLogic5.RL5.Evaluate.AFragmentDeclaringFewerLODsThanTheRigIsEvaluatedAtItsLast",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5AFragmentDeclaringFewerLODsThanTheRigIsEvaluatedAtItsLast::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODSpanTests;

	const FLODSpanRig Rig = AuthorLODSpanRig(*this);
	URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr;
	if (!Rig.Image.IsValid() || !TestNotNull(TEXT("the shared rigs are there"), Rigs))
	{
		return false;
	}
	const TStrongObjectPtr<UDNA3Asset> Asset(NewObject<UDNA3Asset>(GetTransientPackage(), NAME_None, RF_Transient));
	if (!TestTrue(TEXT("an asset takes the image the semantic gate reports: it validates the unit layout alone"), Asset->Import(Rig.Image.ToSharedRef())))
	{
		return false;
	}
	TestEqual(TEXT("the asset counts the LODs of the longer axis"), UE::RL5Module::Tests::RegistryTag(*Asset, TEXT("NumLODs")), FString::FromInt(static_cast<int32>(FLODSpanRig::NumLODs)));

	const TSharedPtr<FRL5SharedRig> Shared = FRL5SharedRigsTestSeam::TakeRig(*Rigs, *Asset).Rig;
	if (!TestTrue(TEXT("the asset's shared rig is created"), Shared.IsValid()))
	{
		return false;
	}
	const FRL5RigLogic& OfTheAsset = Shared->GetRigLogic();
	const pma::ScopedPtr<rl5::RigLogic> LibraryRig = CreateLibraryRig(Rig.Image->TryLock(), n2io::PersistentId(), OfTheAsset);
	if (!TestTrue(TEXT("the library's own rig is created"), static_cast<bool>(LibraryRig)))
	{
		return false;
	}
	TestEqual(TEXT("the rig has the LODs of the longer axis"), OfTheAsset.GetLibraryRig().lods(), FLODSpanRig::NumLODs);
	const rl5::ControlList RawControls = OfTheAsset.GetLibraryRig().controls(rl5::ControlType::Raw);
	TestEqual(TEXT("the raw controls of both fragments are the rig's inputs"), static_cast<int32>(RawControls.length()), 2 * FAuthoredRig::NumControls);

	// By LOD: the weight of the long fragment's first channel, of the short one's at its LOD 1, of the short
	// one's at its LOD 0.
	static const float Weights[FLODSpanRig::NumLODs][3] = {{1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
	const n2io::PersistentId Channels[3] = {Rig.Rigs[0].ChannelIds[0], Rig.Rigs[1].ChannelIds[0], Rig.FineChannel};
	TArray<float> At[FLODSpanRig::NumLODs];
	for (uint32 LOD = 0; LOD < FLODSpanRig::NumLODs; ++LOD)
	{
		At[LOD] = EvaluatedAt(OfTheAsset, LOD);
		TestTrue(*FString::Printf(TEXT("at LOD %u the rig evaluates, bit for bit, as the library's own rig"), LOD), AreTheSameValues(At[LOD], EvaluatedAt(*LibraryRig, RawControls, LOD)));
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			TestEqual(*FString::Printf(TEXT("at LOD %u the weight of channel %d (the long fragment's, the short one's at its LOD 1, at its LOD 0)"), LOD, Channel),
				WeightAt(OfTheAsset, LOD, Channels[Channel]), Weights[LOD][Channel]);
		}
	}
	TestFalse(TEXT("at LOD 1, which both declare, each fragment is at its own LOD 1: not what LOD 0 computes"), AreTheSameValues(At[1], At[0]));
	TestTrue(TEXT("at LODs 2 and 3, which the long fragment alone declares, the short one is at its last LOD: what LOD 1 computes"),
		AreTheSameValues(At[2], At[1]) && AreTheSameValues(At[3], At[1]));
	return true;
}

// The meshes of fragments declaring different LOD counts. Read with the rig's LOD count, the active meshes
// are, at every LOD of the rig and mesh for mesh, those the library's own rig evaluates there: a fragment
// declaring fewer LODs than the rig is read at its last LOD at the rig's LODs past it, as the rig holds it.
// The short fragment's mesh is at its chunk 1, whose standard set is LODs 0 and 1: it is active at both, beside
// the long fragment's and the short one's of its chunk 0 at LOD 0. So a node on a mesh of both fragments' joints
// and morph targets writes, at each mesh LOD, the pose and the curves the library's own rig computes at that
// LOD: at LODs 2 and 3 the short fragment's bones, its animated map and the morph targets of its mesh active at
// its last LOD, as at LOD 1.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5MeshMappingAFragmentsMeshesAreActiveAtTheLODTheRigEvaluatesItAt,
	"RigLogic5.RL5.MeshMapping.AFragmentsMeshesAreActiveAtTheLODTheRigEvaluatesItAt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5MeshMappingAFragmentsMeshesAreActiveAtTheLODTheRigEvaluatesItAt::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODSpanTests;

	const FLODSpanRig Rig = AuthorLODSpanRig(*this);
	URL5SharedRigs* Rigs = GEngine != nullptr ? GEngine->GetEngineSubsystem<URL5SharedRigs>() : nullptr;
	if (!Rig.Image.IsValid() || !TestNotNull(TEXT("the shared rigs are there"), Rigs))
	{
		return false;
	}
	FAnimNodeFixture Fixture;
	const TCHAR* const Prefixes[] = {TEXT(""), TEXT("short_")};
	const FName Fine[] = {FLODSpanRig::FineMorphTargetCurve()};
	Fixture.BuildSkeletalMesh(Prefixes, Fine);
	if (!Fixture.BuildAsset(*this, Rig.Image, n2io::PersistentId(), true))
	{
		return false;
	}
	Fixture.BuildComponent(URL5AnimInstance::StaticClass());
	const TSharedPtr<FRL5SharedRig> Shared = FRL5SharedRigsTestSeam::TakeRig(*Rigs, *Fixture.Asset).Rig;
	if (!TestTrue(TEXT("the asset's shared rig is created"), Shared.IsValid()))
	{
		return false;
	}
	const pma::ScopedPtr<rl5::RigLogic> LibraryRig = CreateLibraryRig(Rig.Image->TryLock(), n2io::PersistentId(), Shared->GetRigLogic());
	if (!TestTrue(TEXT("the library's own rig is created, with the LODs of the longer axis"), LibraryRig && LibraryRig->lods() == FLODSpanRig::NumLODs))
	{
		return false;
	}

	const FDNA3LockedImage LockedRig = Rig.Image->TryLock();
	const FRL5RigNames Names = FRL5RigNames::Read(LockedRig, FLODSpanRig::NumLODs, n2io::PersistentId());
	TestTrue(TEXT("the active meshes are, at every LOD of the rig and mesh for mesh, those the library's own rig evaluates there"),
		Names.ActiveMeshes == EvaluatedMeshes(*LibraryRig, LockedRig.GetDNA()));
	const TArray<n2io::PersistentId> AtTheShortOnesLast({Rig.Rigs[1].MeshId});
	if (TestEqual(TEXT("the active meshes are read for each LOD of the rig"), Names.ActiveMeshes.Num(), static_cast<int32>(FLODSpanRig::NumLODs)))
	{
		TestTrue(TEXT("at LOD 0 the long fragment's mesh, then the short one's of its chunk 0 and of its chunk 1 are active"),
			Names.ActiveMeshes[0] == TArray<n2io::PersistentId>({Rig.Rigs[0].MeshId, Rig.FineMesh, Rig.Rigs[1].MeshId}));
		TestTrue(TEXT("at LOD 1, the short fragment's last, its mesh of chunk 1 is active"), Names.ActiveMeshes[1] == AtTheShortOnesLast);
		TestTrue(TEXT("at LOD 2, past the short fragment's last, its mesh of its last LOD is active"), Names.ActiveMeshes[2] == AtTheShortOnesLast);
		TestTrue(TEXT("at LOD 3, past the short fragment's last, its mesh of its last LOD is active"), Names.ActiveMeshes[3] == AtTheShortOnesLast);
	}

	const TSharedPtr<const FRL5MeshMapping> Mapping = PublishedMappingOf(*this, *Shared, *Fixture.Asset, *Fixture.Mesh, ERL5NameCheck::Skip);
	if (!Mapping.IsValid())
	{
		return false;
	}
	// Each fragment's two controls in turn.
	const float ControlValues[] = {1.0f, 0.5f, 0.75f, 0.25f};
	Fixture.SetControls(ControlValues);
	for (uint32 LOD = 0; LOD < FLODSpanRig::NumLODs; ++LOD)
	{
		const FString What = FString::Printf(TEXT("mesh LOD %u"), LOD);
		// The short one's two of its chunk 1 at every LOD, the long fragment's two and the short one's of its chunk 0 at LOD 0.
		TestEqual(*(What + TEXT(": the morph target curves the mapping writes")), Mapping->GetLOD(FRL5RigLOD{LOD}).MorphTargets.Num(), LOD == 0 ? 5 : 2);
		Fixture.SetMeshLOD(static_cast<int32>(LOD));
		Fixture.Tick();
		const FRL5RigInstance* Evaluated = Fixture.Native()->GetRigInstance();
		TestTrue(*(What + TEXT(": the node evaluates one instance, of the asset's shared rig, at that LOD")), Evaluated != nullptr && &Evaluated->GetRigLogic() == &Shared->GetRigLogic() && Evaluated->GetLibraryInstance().lod(0u) == LOD);
		FAnimNodeFixture::FExpected Expected;
		if (!Fixture.Expect(*this, *LibraryRig, LOD, Rig.Rigs, ControlValues, Expected))
		{
			return false;
		}
		Expected.Rigs[0].bEvaluated = LOD == 0;
		Expected.Rigs[0].bMeshActive = LOD == 0;
		Fixture.TestIsExpected(*this, *What, Expected);
		const UE::Anim::FCurveElement* FineCurve = Fixture.FindCurve(FLODSpanRig::FineMorphTargetCurve());
		TestTrue(*(What + TEXT(": the short fragment's morph target of its LOD 0 is written at LOD 0 alone, with the rig's weight")),
			LOD == 0 ? (FineCurve != nullptr && FineCurve->Value == ControlValues[FAuthoredRig::NumControls]) : FineCurve == nullptr);
	}
	return true;
}

// A fragment declaring no LOD beside one declaring two, of one asset: its objects are at its chunk 0, which states
// the set of no LOD, so the semantic gate passes it (a populated chunk past the sets stated is LODChunkBeyondDeclared).
// The rig has the two LODs. A chunk stating no LOD is reserved like any and compiled by no module (RigLogic.h,
// `reserve`): the undeclared fragment's channel is an object of the rig, as of the library's own, and no LOD
// evaluates it. No mesh of it is active at any LOD: the active meshes are, mesh for mesh, those the library's own
// rig evaluates.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5MeshMappingAFragmentDeclaringNoLODCountHasNoActiveMesh,
	"RigLogic5.RL5.MeshMapping.AFragmentDeclaringNoLODCountHasNoActiveMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5MeshMappingAFragmentDeclaringNoLODCountHasNoActiveMesh::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODSpanTests;

	FAuthoredRig Declaring;
	FAuthoredRig Undeclared;
	TSharedPtr<FDNA3Image> Image;
	{
		auto DNA = pma::makeScoped<dna3::DNA>(FDNA3ImageTestSeam::GetMemoryResources()->Get(EDNA3MemoryCategory::Scratch));
		auto UndeclaredFragment = AuthorRigFragment(Undeclared, 1u, 1u, 0u, 0u, TEXT("none_"));
		{
			auto Spans = UndeclaredFragment->descriptor().lodSpans();
			verify(Spans.resize(1u, n2io::Propagation::Off));
			Spans[0] = dna3::kNoLOD;
		}
		if (!TestTrue(TEXT("the authored fragments attach"),
			DNA->attach(AuthorRigFragment(Declaring, 1u, 0u, 2u, 0u, TEXT(""))) && DNA->attach(MoveTemp(UndeclaredFragment))))
		{
			return false;
		}
		Image = ToImage(*this, *DNA);
	}
	const FDNA3LockedImage LockedImage = Image.IsValid() ? Image->TryLock() : FDNA3LockedImage();
	const TSharedPtr<FRL5RigLogic> Rig = Image.IsValid() ? ValueOrNull(FRL5RigLogic::Create(LockedImage, FRL5Configuration())) : nullptr;
	if (!TestTrue(TEXT("the image compiles"), Rig.IsValid()))
	{
		return false;
	}
	const pma::ScopedPtr<rl5::RigLogic> LibraryRig = CreateLibraryRig(LockedImage, n2io::PersistentId(), *Rig);
	if (!TestTrue(TEXT("the library's own rig is created, with the LODs the one fragment declares"), LibraryRig && LibraryRig->lods() == 2u && Rig->GetLibraryRig().lods() == 2u))
	{
		return false;
	}
	TestEqual(TEXT("at LOD 0 the declaring fragment's channel follows its control"), WeightAt(*Rig, 0u, Declaring.ChannelIds[0]), 1.0f);
	const pma::ScopedPtr<rl5::Binding> OfTheLibrary = pma::makeScoped<rl5::Binding>(FDNA3ImageTestSeam::GetMemoryResources()->Get(EDNA3MemoryCategory::Scratch));
	TestTrue(TEXT("the undeclared fragment's channel, of a chunk stating no LOD, binds to a slot of the rig as of the library's own"),
		static_cast<bool>(LibraryRig->bind(OfTheLibrary.get(), rl5::AddressSpace::BlendShapeWeight, rl5::ConstArrayView<n2io::PersistentId>(&Undeclared.ChannelIds[0], 1)))
		&& WeightAt(*Rig, 0u, Undeclared.ChannelIds[0]) >= 0.0f);
	for (uint32 LOD = 0; LOD < 2u; ++LOD)
	{
		TestEqual(*FString::Printf(TEXT("at LOD %u no module computes the undeclared fragment's channel: its control at 1, its weight stays 0"), LOD),
			WeightAt(*Rig, LOD, Undeclared.ChannelIds[0]), 0.0f);
	}

	const FRL5RigNames Names = FRL5RigNames::Read(LockedImage, 2u, n2io::PersistentId());
	TestTrue(TEXT("the active meshes are, at every LOD of the rig and mesh for mesh, those the library's own rig evaluates there"),
		Names.ActiveMeshes == EvaluatedMeshes(*LibraryRig, LockedImage.GetDNA()));
	TestTrue(TEXT("the declaring fragment's mesh at LOD 0 and none of the undeclared fragment at any LOD"),
		Names.ActiveMeshes.Num() == 2 && Names.ActiveMeshes[0] == TArray<n2io::PersistentId>({Declaring.MeshId}) && Names.ActiveMeshes[1].IsEmpty());
	return true;
}

#endif
