// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "Misc/CoreDelegates.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA && !USE_MMAPPED_SHADERARCHIVE

#include "Async/ParallelFor.h"
#include "HAL/FileManager.h"
#include "Hash/ShaderHash.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryWriter.h"
#include "ShaderCodeArchive.h"
#include "ShaderLibrary/ShaderLibraryInput.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShaderLibraryInputTest,
	"System.RenderCore.Shaders.OrdinaryLibraryInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FShaderLibraryInputTest::RunTest(const FString& Parameters)
{
	FSerializedShaderArchive Source;
	const uint8 Code[3][4] = {{0x11, 0x12, 0x13, 0x14}, {0x21, 0x22, 0x23, 0x24}, {0x31, 0x32, 0x33, 0x34}};
	TArray<FSharedBuffer> CodeForShader;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FShaderHash Hash;
		Hash.Hash = Index == 0 ? 30 : Index == 1 ? 10 : 20;
		int32 AddedIndex = INDEX_NONE;
		TestTrue(TEXT("Fixture shader is added once"), Source.FindOrAddShader(Hash, AddedIndex));
		TestEqual(TEXT("Fixture shader index is stable"), AddedIndex, Index);
		FShaderCodeEntry& Entry = Source.ShaderEntries[Index];
		Entry.Size = 4;
		Entry.SetUncompressedSize(4);
		Entry.SetFrequency(SF_Vertex);
		CodeForShader.Add(FSharedBuffer::Clone(Code[Index], sizeof(Code[Index])));
	}
	FShaderHash MapHash;
	MapHash.Hash = 77;
	Source.ShaderMapHashes.Add(MapHash);
	Source.ShaderMapHashTable.Add(GetTypeHash(MapHash), 0);
	FShaderMapEntry& Map = Source.ShaderMapEntries.AddDefaulted_GetRef();
	Map.ShaderIndicesOffset = 0;
	Map.NumShaders = 3;
	Source.ShaderIndices = {2, 0, 1};
	Source.SortByHashes(CodeForShader);
	Source.Finalize();

	TArray<uint8> FileBytes;
	{
		FMemoryWriter Writer(FileBytes);
		TestTrue(TEXT("Ordinary header version serializes"), FSerializedShaderArchive::SerializeHeaderVersion(Writer));
		Source.Serialize(Writer);
		for (const FSharedBuffer& Bytes : CodeForShader)
		{
			Writer.Serialize(const_cast<void*>(Bytes.GetData()), Bytes.GetSize());
		}
	}
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation/ShaderLibraryInput"));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Path = FPaths::Combine(Directory,
		TEXT("ShaderArchive-InputFixture-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".ushaderbytecode"));
	if (!TestTrue(TEXT("Fixture archive written"), FFileHelper::SaveArrayToFile(FileBytes, *Path)))
	{
		return false;
	}
	FString Error;
	TUniquePtr<IShaderLibraryInput> Input = OpenOrdinaryShaderLibraryInput(Path, Error);
	if (!TestTrue(TEXT("Range-oriented ordinary input opens"), Input != nullptr))
	{
		IFileManager::Get().Delete(*Path);
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("Metadata maps remain resident"), Input->GetMetadata().GetNumShaderMaps(), 1);
	TestEqual(TEXT("Metadata shader hashes remain resident"), Input->GetMetadata().GetNumShaders(), 3);
	TestFalse(TEXT("Ordinary input keeps the default unknown platform hash"), Input->GetShaderPlatformHash(0).IsKnown());
	TestEqual(TEXT("Metadata map membership preserves semantic slot zero"), Input->GetMetadata().GetShaderIndices()[0], uint32(1));
	TestEqual(TEXT("Metadata map lookup survives roundtrip"), Input->GetMetadata().FindShaderMap(MapHash), 0);
	TestEqual(TEXT("Sorted metadata remaps first semantic shader"),
		Input->GetMetadata().GetShaderHashes()[Input->GetMetadata().GetShaderIndices()[0]].Hash, uint64(20));
	TArray<int32> Request = {2, 0, 2};
	TArray<FSharedBuffer> Output;
	const bool bRangeRead = Input->ReadShaderCode(Request, Output, Error);
	TestTrue(TEXT("Out-of-offset-order request succeeds"), bRangeRead);
	if (bRangeRead && Output.Num() == 3 && Output[0].GetSize() == 4 && Output[1].GetSize() == 4 && Output[2].GetSize() == 4)
	{
		TestEqual(TEXT("First requested code retains caller order"), static_cast<const uint8*>(Output[0].GetData())[0], Code[0][0]);
		TestEqual(TEXT("Second requested code retains caller order"), static_cast<const uint8*>(Output[1].GetData())[0], Code[1][0]);
		TestEqual(TEXT("Duplicate requested code retains caller order"), static_cast<const uint8*>(Output[2].GetData())[0], Code[0][0]);
	}
	else
	{
		AddError(TEXT("Reader did not return three requested buffers"));
	}
	TArray<int32> Empty;
	TestTrue(TEXT("Empty code request succeeds"), Input->ReadShaderCode(Empty, Output, Error));
	TestEqual(TEXT("Empty code request has no buffers"), Output.Num(), 0);
	Request = {99};
	TestFalse(TEXT("Invalid metadata index is rejected"), Input->ReadShaderCode(Request, Output, Error));
	TestTrue(TEXT("Invalid index reports an error"), !Error.IsEmpty());
	TestEqual(TEXT("Failed request retains its output slot"), Output.Num(), 1);
	TestFalse(TEXT("Invalid index has no buffer"), bool(Output[0]));

	TUniquePtr<IShaderLibraryInput> Whole = OpenOrdinaryShaderLibraryInputWhole(Path, Error);
	if (TestTrue(TEXT("Whole-file ordinary input opens"), Whole != nullptr))
	{
		Request = {1, 0};
		const bool bWholeRead = Whole->ReadShaderCode(Request, Output, Error);
		TestTrue(TEXT("Whole-file view read succeeds"), bWholeRead);
		if (bWholeRead && Output.Num() == 2 && Output[0].GetSize() == 4 && Output[1].GetSize() == 4)
		{
			TestEqual(TEXT("Whole-file semantic read returns first requested code"), static_cast<const uint8*>(Output[0].GetData())[0], Code[2][0]);
			TestEqual(TEXT("Whole-file semantic read returns second requested code"), static_cast<const uint8*>(Output[1].GetData())[0], Code[1][0]);
		}
		else
		{
			AddError(TEXT("Whole-file reader did not return two requested buffers"));
		}

		bool ReadSucceeded[8] = {};
		ParallelFor(UE_ARRAY_COUNT(ReadSucceeded), [&](int32 Index)
		{
			TArray<FSharedBuffer> ConcurrentOutput;
			FString ConcurrentError;
			IShaderLibraryInput& ConcurrentInput = (Index % 2) != 0 ? *Input : *Whole;
			ReadSucceeded[Index] = ConcurrentInput.ReadShaderCode(Request, ConcurrentOutput, ConcurrentError)
				&& ConcurrentOutput.Num() == 2
				&& ConcurrentOutput[0].GetView().EqualBytes(CodeForShader[1].GetView())
				&& ConcurrentOutput[1].GetView().EqualBytes(CodeForShader[0].GetView());
		});
		for (bool bSucceeded : ReadSucceeded)
		{
			TestTrue(TEXT("Concurrent calls retain independent outputs"), bSucceeded);
		}
	}
	FSharedBuffer Owned = Output.Num() > 0 && Output[0].GetSize() == 4 ? Output[0] : FSharedBuffer();

	// A source truncated after import must not discard the earlier successful reads.
	FileBytes.Pop(EAllowShrinking::No);
	if (TestTrue(TEXT("Fixture truncated after import"), FFileHelper::SaveArrayToFile(FileBytes, *Path)))
	{
		Request = {2, 0, 1};
		TestFalse(TEXT("Truncated shader read fails"), Input->ReadShaderCode(Request, Output, Error));
		TestTrue(TEXT("Truncated shader read reports an error"), !Error.IsEmpty());
		if (TestEqual(TEXT("Partial batch retains requested slots"), Output.Num(), 3))
		{
			TestFalse(TEXT("Unread shader has no buffer"), bool(Output[0]));
			TestTrue(TEXT("First completed shader survives batch failure"), Output[1].GetView().EqualBytes(CodeForShader[0].GetView()));
			TestTrue(TEXT("Second completed shader survives batch failure"), Output[2].GetView().EqualBytes(CodeForShader[1].GetView()));
		}
	}
	Output.Reset();
	Whole.Reset();
	Input.Reset();
	IFileManager::Get().Delete(*Path);
	if (Owned)
	{
		TestEqual(TEXT("Returned view owns backing bytes after input and file close"),
			static_cast<const uint8*>(Owned.GetData())[0], Code[2][0]);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA && !USE_MMAPPED_SHADERARCHIVE
