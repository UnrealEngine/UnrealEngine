// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/PCGDynamicMeshTestHelpers.h"

#if WITH_EDITOR

#include "PCGContext.h"
#include "Data/PCGDynamicMeshData.h"
#include "Tests/PCGTestsCommon.h"

#include "UDynamicMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"

namespace PCGDynamicMeshTestHelpers
{
	UPCGDynamicMeshData* MakeBox(int32 Steps)
	{
		UDynamicMesh* Mesh = NewObject<UDynamicMesh>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Mesh, FGeometryScriptPrimitiveOptions(), FTransform::Identity, 100.0f, 100.0f, 100.0f, Steps, Steps, Steps);

		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		Data->Initialize(Mesh, /*bCanTakeOwnership=*/true);
		return Data;
	}

	const UPCGDynamicMeshData* Run(PCGTestsCommon::FTestData& TestData, UPCGDynamicMeshData* Input)
	{
		FPCGTaggedData& TaggedInput = TestData.InputData.TaggedData.Emplace_GetRef();
		TaggedInput.Pin = PCGPinConstants::DefaultInputLabel;
		TaggedInput.Data = Input;

		const FPCGElementPtr Element = TestData.Settings->GetElement();
		const TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
		while (!Element->Execute(Context.Get())) {}

		const TArray<FPCGTaggedData> Outputs = Context->OutputData.GetInputsByPin(PCGPinConstants::DefaultOutputLabel);
		return Outputs.Num() == 1 ? Cast<const UPCGDynamicMeshData>(Outputs[0].Data) : nullptr;
	}

	int32 GetNumTriangles(const UPCGDynamicMeshData* Data)
	{
		return Data->GetDynamicMesh()->GetTriangleCount();
	}

	FBox GetBounds(const UPCGDynamicMeshData* Data)
	{
		FBox Box;
		Data->GetDynamicMesh()->ProcessMesh([&Box](const UE::Geometry::FDynamicMesh3& Mesh)
		{
			Box = static_cast<FBox>(Mesh.GetBounds());
		});
		return Box;
	}
}

#endif // WITH_EDITOR
