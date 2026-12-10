// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/Skeleton.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexSkinWeightsAttribute.h"
#include "DynamicMeshToMeshDescription.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshBoneWeightFunctions.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "SkeletalMeshAttributes.h"
#include "UDynamicMesh.h"

// Tests for UE-401716: a skin weight profile name too long for its prefixed attribute
// name must be rejected up front instead of failing the FName constructor's fatal
// length check when the mesh is written.

namespace UE::GeometryScriptTests::ProfileNameLocals
{

using namespace UE::Geometry;

static FName MakeLongProfileName()
{
	return FName(FString::ChrN(NAME_SIZE - 4, TEXT('x')));
}

static UDynamicMesh* MakeBoxMesh()
{
	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	FGeometryScriptPrimitiveOptions PrimitiveOptions;
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
		Mesh, PrimitiveOptions, FTransform::Identity, 10.0f, 10.0f, 10.0f);
	return Mesh;
}

} // namespace UE::GeometryScriptTests::ProfileNameLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptLongSkinWeightProfileNameTest,
	"GeometryScript.BoneWeights.SkinWeightProfileName.TooLong",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptLongSkinWeightProfileNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::ProfileNameLocals;
	using namespace UE::Geometry;

	const FName LongProfileName = MakeLongProfileName();

	// Attribute-name helpers reject the name instead of constructing an over-long FName
	{
		UTEST_TRUE("Name is detected as too long", FSkeletalMeshAttributes::IsSkinWeightProfileNameTooLong(LongProfileName));
		UTEST_FALSE("Name is not a valid profile name", FSkeletalMeshAttributes::IsValidSkinWeightProfileName(LongProfileName));
		UTEST_FALSE("A normal name is not too long", FSkeletalMeshAttributes::IsSkinWeightProfileNameTooLong(FName("Profile")));
	}

	// Only the plain name counts against the limit: FName stores a canonical trailing "_number"
	// separately, so a numbered name at the boundary is representable and must stay usable
	{
		const FString Prefix = MeshAttribute::Vertex::SkinWeights.ToString() + TEXT("-");
		const FString MaxPlainName = FString::ChrN(NAME_SIZE - 1 - Prefix.Len(), TEXT('x'));
		UTEST_FALSE("Longest plain name fits", FSkeletalMeshAttributes::IsSkinWeightProfileNameTooLong(FName(MaxPlainName)));
		UTEST_TRUE("One more character is too long", FSkeletalMeshAttributes::IsSkinWeightProfileNameTooLong(FName(MaxPlainName + TEXT("y"))));

		const FName NumberedProfileName(MaxPlainName + TEXT("_7"));
		UTEST_TRUE("Premise: the display string exceeds the limit",
			Prefix.Len() + static_cast<int32>(NumberedProfileName.GetStringLength()) > NAME_SIZE - 1);
		UTEST_FALSE("A canonical numeric suffix does not count", FSkeletalMeshAttributes::IsSkinWeightProfileNameTooLong(NumberedProfileName));
		UTEST_TRUE("Numbered name is a valid profile name", FSkeletalMeshAttributes::IsValidSkinWeightProfileName(NumberedProfileName));

		// registering builds the real attribute FName; this would trip the fatal length check
		// if the suffix counted toward the stored name
		FMeshDescription MeshDescription;
		FSkeletalMeshAttributes MeshAttributes(MeshDescription);
		MeshAttributes.Register();
		UTEST_TRUE("Numbered profile registers", MeshAttributes.RegisterSkinWeightAttribute(NumberedProfileName));
		UTEST_TRUE("Numbered profile round-trips",
			MeshAttributes.GetSkinWeightProfileNames(true).Contains(NumberedProfileName));
	}

	// MeshCreateBoneWeights rejects the profile name
	{
		UDynamicMesh* const Mesh = MakeBoxMesh();
		AddExpectedError(TEXT("MeshCreateBoneWeights: Profile name is too long"), EAutomationExpectedErrorFlags::Contains, 1);

		bool bProfileExisted = true;
		FGeometryScriptBoneWeightProfile Profile;
		Profile.ProfileName = LongProfileName;
		UGeometryScriptLibrary_MeshBoneWeightFunctions::MeshCreateBoneWeights(Mesh, bProfileExisted, false, Profile);

		UTEST_FALSE("No profile reported", bProfileExisted);
		UTEST_NULL("No skin weight attribute was attached", Mesh->GetMeshRef().Attributes()->GetSkinWeightsAttribute(LongProfileName));
	}

	// TransferBoneWeightsFromMesh rejects the target profile name
	{
		UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
		UDynamicMesh* const SourceMesh = MakeBoxMesh();
		UDynamicMesh* const TargetMesh = MakeBoxMesh();

		AddExpectedError(TEXT("TransferBoneWeightsFromMesh: Target Profile name is too long"), EAutomationExpectedErrorFlags::Contains, 1);

		FGeometryScriptTransferBoneWeightsOptions Options;
		Options.TargetProfile.ProfileName = LongProfileName;
		UGeometryScriptLibrary_MeshBoneWeightFunctions::TransferBoneWeightsFromMesh(
			SourceMesh, TargetMesh, Options, FGeometryScriptMeshSelection(), Debug);

		UTEST_EQUAL("One error was appended", Debug->Messages.Num(), 1);
	}

	// ComputeSmoothBoneWeights rejects the profile name
	{
		UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
		UDynamicMesh* const Mesh = MakeBoxMesh();
		USkeleton* const Skeleton = NewObject<USkeleton>();

		AddExpectedError(TEXT("ComputeSmoothBoneWeights: Profile name is too long"), EAutomationExpectedErrorFlags::Contains, 1);

		FGeometryScriptBoneWeightProfile Profile;
		Profile.ProfileName = LongProfileName;
		UGeometryScriptLibrary_MeshBoneWeightFunctions::ComputeSmoothBoneWeights(
			Mesh, Skeleton, FGeometryScriptSmoothBoneWeightsOptions(), Profile, Debug);

		UTEST_EQUAL("One error was appended", Debug->Messages.Num(), 1);
		UTEST_TRUE("Mesh still has attributes", Mesh->GetMeshRef().HasAttributes());
		UTEST_NULL("No skin weight attribute was attached", Mesh->GetMeshRef().Attributes()->GetSkinWeightsAttribute(LongProfileName));
	}

	// A mesh already carrying the profile converts without a fatal check; the profile is skipped
	{
		FDynamicMesh3 Mesh;
		Mesh.AppendVertex(FVector3d::Zero());
		Mesh.AppendVertex(FVector3d(1, 0, 0));
		Mesh.AppendVertex(FVector3d(0, 1, 0));
		Mesh.AppendTriangle(0, 1, 2);
		Mesh.EnableAttributes();
		Mesh.Attributes()->AttachSkinWeightsAttribute(LongProfileName, new FDynamicMeshVertexSkinWeightsAttribute(&Mesh));

		FMeshDescription MeshDescription;
		FSkeletalMeshAttributes MeshAttributes(MeshDescription);
		MeshAttributes.Register();

		AddExpectedMessage(TEXT("could not create skin weight attribute for profile"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

		FDynamicMeshToMeshDescription Converter;
		Converter.Convert(&Mesh, MeshDescription);

		UTEST_EQUAL("Long-named profile was skipped", MeshAttributes.GetSkinWeightProfileNames(true).Num(), 0);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
