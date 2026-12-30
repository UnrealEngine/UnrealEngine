// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Rendering/SkeletalMeshAttributeVertexBuffer.h"
#include "Rendering/SkeletalMeshDuplicatedVerticesBuffer.h"
#include "RenderingThread.h"

// Both buffers are in RenderAssets, whose own tests run without an RHI and cover the bytes. This covers the RHI buffers.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshBufferRHITest,
	"System.Engine.Rendering.SkeletalMeshBuffers.RHI",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter
	| EAutomationTestFlags::NonNullRHI)

bool FSkeletalMeshBufferRHITest::RunTest(const FString& Parameters)
{
	FDuplicatedVerticesBuffer Duplicates;
	Duplicates.Init(3, { { 0, { 2 } }, { 2, { 0 } } });

	FSkeletalMeshAttributeVertexBuffer Attributes;
	Attributes.Init(PF_R16F, 2, 1, { 1.0f, -2.0f });

	uint32 DuplicatesSize = 0;
	uint32 DuplicatesIndexSize = 0;
	bool bInitialized = false;
	bool bCopied = false;
	bool bMoved = false;
	bool bReleased = false;
	ENQUEUE_RENDER_COMMAND(SkeletalMeshBufferRHITest)([&](FRHICommandListImmediate& RHICmdList)
	{
		Duplicates.InitResource(RHICmdList);
		Attributes.InitResource(RHICmdList);
		bInitialized = IsValidRef(Duplicates.DuplicatedVerticesIndexBuffer)
			&& IsValidRef(Duplicates.LengthAndIndexDuplicatedVerticesIndexBuffer)
			&& Attributes.GetSRV() != nullptr;
		if (bInitialized)
		{
			DuplicatesSize = Duplicates.DuplicatedVerticesIndexBuffer.VertexBufferRHI->GetSize();
			DuplicatesIndexSize = Duplicates.LengthAndIndexDuplicatedVerticesIndexBuffer.VertexBufferRHI->GetSize();

			const FVertexBufferAndSRV& Source = Duplicates.DuplicatedVerticesIndexBuffer;
			FVertexBufferAndSRV Copy = Source;
			Copy.Size = 8;
			bCopied = Copy.VertexBufferRHI == Source.VertexBufferRHI && Copy.VertexBufferSRV == Source.VertexBufferSRV;

			const FVertexBufferAndSRV Moved = MoveTemp(Copy);
			bMoved = Moved.VertexBufferRHI == Source.VertexBufferRHI && Moved.VertexBufferSRV == Source.VertexBufferSRV
				&& Moved.Size == 8 && !Copy.VertexBufferRHI && !Copy.VertexBufferSRV;
		}

		Duplicates.ReleaseResource();
		Attributes.ReleaseResource();
		bReleased = !Duplicates.DuplicatedVerticesIndexBuffer.VertexBufferRHI
			&& !Duplicates.DuplicatedVerticesIndexBuffer.VertexBufferSRV
			&& !Duplicates.LengthAndIndexDuplicatedVerticesIndexBuffer.VertexBufferRHI
			&& !Duplicates.LengthAndIndexDuplicatedVerticesIndexBuffer.VertexBufferSRV
			&& Attributes.GetSRV() == nullptr;
	});
	FlushRenderingCommands();

	TestTrue(TEXT("Every buffer and its view are created"), bInitialized);
	TestEqual(TEXT("The duplicates buffer holds one index per duplicate"), DuplicatesSize, static_cast<uint32>(2 * sizeof(uint32)));
	TestEqual(TEXT("The length and index buffer holds one pair per vertex"), DuplicatesIndexSize, static_cast<uint32>(3 * sizeof(FIndexLengthPair)));
	TestTrue(TEXT("A copy refers to the same buffer and view"), bCopied);
	TestTrue(TEXT("A move takes the buffer, the view and the size"), bMoved);
	TestTrue(TEXT("Every buffer and its view are released"), bReleased);
	return true;
}

#endif
