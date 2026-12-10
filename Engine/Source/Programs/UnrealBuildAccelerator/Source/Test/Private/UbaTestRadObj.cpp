// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UbaTest.h"
#include "UbaTestObjectFile.h"
#include "UbaApplicationRules.h"
#include "UbaFileAccessor.h"
#include "UbaObjectFile.h"
#include "UbaRadObj.h"
#include "UbaWorkManager.h"
#include <oodle2.h>

namespace uba
{
	UBA_DEFINE_TEST_GROUP(RadObj, 8);

	namespace
	{
		bool CheckTypeSidecar(Logger& logger, const Vector<u8>& output, u64 outputSize, const RADCOBJ_Header& header, u64 expectedLeafCount)
		{
			const RADCOBJ_Directory& types = header.dirs[RADCOBJ_DirectoryKind_DebugT_Header];
			CHECK_TRUE(types.offset <= outputSize && types.size <= outputSize - types.offset);
			CHECK_TRUE(types.size == sizeof(RADCOBJ_TypesHeader));
			RADCOBJ_TypesHeader typeHeader = ReadTest<RADCOBJ_TypesHeader>(output.data() + types.offset);
			CHECK_TRUE(typeHeader.leaf_count == expectedLeafCount);

			const RADCOBJ_Directory& offsets = header.dirs[RADCOBJ_DirectoryKind_DebugT_LeafOffsets];
			CHECK_TRUE(offsets.offset <= outputSize && offsets.size <= outputSize - offsets.offset);
			CHECK_TRUE(offsets.size == expectedLeafCount * sizeof(u32));
			for (u64 index = 1; index < expectedLeafCount; ++index)
			{
				u32 previous = ReadTest<u32>(output.data() + offsets.offset + (index - 1) * sizeof(u32));
				u32 current = ReadTest<u32>(output.data() + offsets.offset + index * sizeof(u32));
				// All but the final record in either fixture occupy four bytes.
				CHECK_TRUE(u64(current) == u64(previous) + 4);
			}

			const RADCOBJ_Directory& ipiBits = header.dirs[RADCOBJ_DirectoryKind_DebugT_IpiBits];
			CHECK_TRUE(ipiBits.offset <= outputSize && ipiBits.size <= outputSize - ipiBits.offset);
			CHECK_TRUE(ipiBits.size == ((expectedLeafCount + 31) / 32) * sizeof(u32));
			for (u64 index = 0; index < expectedLeafCount; ++index)
			{
				u32 bits = ReadTest<u32>(output.data() + ipiBits.offset + (index / 32) * sizeof(u32));
				CHECK_TRUE((bits & (1u << (index % 32))) == 0); // Both fixtures contain only TPI leaves.
			}
			return true;
		}

		Vector<u8> MakeTestObj()
		{
			Vector<u8> data;
			data.resize(1200 * 1024);
			u32 random = 0x12345678;
			// Compressible/raw/compressible segments exercise both storage modes
			// and a final segment smaller than the configured segment size.
			for (u64 index = 512 * 1024; index != 1024 * 1024; ++index)
			{
				random ^= random << 13;
				random ^= random >> 17;
				random ^= random << 5;
				data[index] = u8(random);
			}

			TestCoffHeader header;
			header.sectionCount = 3;
			WriteTest(data, 0, header);
			TestCoffSection sections[3] = {};
			memcpy(sections[0].name, ".text", 5);
			sections[0].rawOffset = 140;
			sections[0].rawSize = 16;
			sections[0].relocationsOffset = 156;
			sections[0].relocationCount = 2;
			memcpy(sections[1].name, ".debug$T", 8);
			sections[1].rawOffset = 176;
			sections[1].rawSize = 14;
			memcpy(sections[2].name, ".debug$S", 8);
			sections[2].rawOffset = 190;
			sections[2].rawSize = 16;
			memcpy(data.data() + sizeof(header), sections, sizeof(sections));

			TestCoffRelocation relocations[2] = { { 4, 7, 1 }, { 8, 9, 4 } };
			memcpy(data.data() + 156, relocations, sizeof(relocations));

			const u8 typeData[14] = {
				4, 0, 0, 0,             // CodeView signature
				2, 0, 0x01, 0x10,       // LF record: size=2, kind=0x1001
				4, 0, 0x02, 0x10, 7, 8  // LF record: size=4, kind=0x1002
			};
			memcpy(data.data() + 176, typeData, sizeof(typeData));

			const u8 debugSData[16] = {
				4, 0, 0, 0,             // CodeView signature
				0xf1, 0, 0, 0,          // symbols subsection
				4, 0, 0, 0,             // payload size
				2, 0, 0x07, 0x11        // S_GDATA32 record header
			};
			memcpy(data.data() + 190, debugSData, sizeof(debugSData));
			return data;
		}

		Vector<u8> MakeNormalTypeSidecarObj()
		{
			Vector<u8> data;
			data.resize(64 * 1024);
			TestCoffHeader header;
			header.sectionCount = 1;
			WriteTest(data, 0, header);
			TestCoffSection section;
			memcpy(section.name, ".debug$T", 8);
			section.rawOffset = 64;
			u64 cursor = section.rawOffset;
			u32 signature = 4;
			WriteTest(data, cursor, signature);
			cursor += sizeof(signature);
			for (u16 kind = 0x1000; kind <= 0x1100; ++kind)
			{
				u16 leafSize = 2;
				WriteTest(data, cursor, leafSize);
				WriteTest(data, cursor + 2, kind);
				cursor += 4;
			}

			// A named UDT gives the final leaf a different size from the preceding records.
			u16 leafSize = 20;
			u16 leafKind = 0x1507;
			WriteTest(data, cursor, leafSize);
			WriteTest(data, cursor + 2, leafKind);
			u8 payload[18] = {};
			payload[2] = 0x00;
			payload[3] = 0x02; // CV_PROP_HAS_UNIQUE_NAME
			payload[12] = 'A';
			payload[14] = 'U';
			payload[15] = 'D';
			payload[16] = 'T';
			memcpy(data.data() + cursor + 4, payload, sizeof(payload));
			cursor += u64(leafSize) + 2;
			section.rawSize = u32(cursor - section.rawOffset);
			WriteTest(data, sizeof(header), section);
			return data;
		}
	}

	UBA_TEST_IF(RadObj, PortableContainer, UBA_USE_RADCOBJ)
	{
		(void)subCtx;
		Vector<u8> original = MakeTestObj();
		RadObjWriter writer(logger, 2);
		CHECK_TRUE(writer.Prepare(original.data(), original.size(), TC("synthetic.obj")));
		Vector<u8> output;
		output.resize(size_t(writer.GetRequiredCapacity()));
		u64 outputSize = 0;
		CHECK_TRUE(writer.WriteInPlace(output.data(), output.size(), outputSize, TC("synthetic.obj")));
		CHECK_TRUE(outputSize <= output.size());
		CHECK_TRUE(IsRadObj(output.data(), outputSize));

		CHECK_TRUE(outputSize >= sizeof(RADCOBJ_Header));
		RADCOBJ_Header header = ReadTest<RADCOBJ_Header>(output.data());
		CHECK_TRUE(header.magic == RADCOBJ_MAGIC);
		CHECK_TRUE(header.version == RADCOBJ_VERSION);
		const RADCOBJ_CompressorInfo& info = header.compressor;
		CHECK_TRUE(info.raw_size == original.size());
		CHECK_TRUE(info.segment_size == 512 * 1024);
		CHECK_TRUE(info.segment_count == 3);
		CHECK_TRUE(info.sdk_type == RADCOBJ_SDK_OODLE2);
		CHECK_TRUE(sizeof(header) + info.segment_count * sizeof(RADCOBJ_Segment) <= outputSize);

		Vector<u8> reconstructed;
		reconstructed.resize(original.size());
		u32 rawSegmentCount = 0;
		u32 compressedSegmentCount = 0;
		for (u64 index = 0; index != info.segment_count; ++index)
		{
			RADCOBJ_Segment segment = ReadTest<RADCOBJ_Segment>(output.data() + sizeof(header) + index * sizeof(RADCOBJ_Segment));
			CHECK_TRUE(segment.size != 0);
			CHECK_TRUE(segment.offset <= outputSize && segment.size <= outputSize - segment.offset);
			CHECK_TRUE((segment.flags & ~RADCOBJ_SegmentFlag_Uncompressed) == 0);
			u64 rawOffset = index * info.segment_size;
			u64 rawSize = Min<u64>(info.segment_size, info.raw_size - rawOffset);
			if ((segment.flags & RADCOBJ_SegmentFlag_Uncompressed) != 0)
			{
				++rawSegmentCount;
				CHECK_TRUE(segment.size == rawSize);
				memcpy(reconstructed.data() + rawOffset, output.data() + segment.offset, size_t(rawSize));
			}
			else
			{
				++compressedSegmentCount;
				CHECK_TRUE(segment.size < rawSize);
				OO_SINTa decoded = OodleLZ_Decompress(output.data() + segment.offset, segment.size,
					reconstructed.data() + rawOffset, OO_SINTa(rawSize),
					OodleLZ_FuzzSafe_Yes, OodleLZ_CheckCRC_No, OodleLZ_Verbosity_None,
					nullptr, 0, nullptr, nullptr, nullptr, 0, OodleLZ_Decode_Unthreaded);
				CHECK_TRUE(decoded == OO_SINTa(rawSize));
			}
		}
		CHECK_TRUE(rawSegmentCount != 0 && compressedSegmentCount != 0);
		CHECK_TRUE(memcmp(reconstructed.data(), original.data(), original.size()) == 0);

		ObjectFile* objectFile = ObjectFile::Parse(logger, ObjectFileParseMode_All, output.data(), outputSize, TC("synthetic.obj"));
		CHECK_TRUE(objectFile != nullptr);
		CHECK_TRUE(objectFile->GetDataSize() == original.size());
		CHECK_TRUE(memcmp(objectFile->GetData(), original.data(), original.size()) == 0);
		delete objectFile;

		CHECK_TRUE(CheckTypeSidecar(logger, output, outputSize, header, 2));
		const RADCOBJ_Directory& debugS = header.dirs[RADCOBJ_DirectoryKind_DebugS_Index];
		CHECK_TRUE(debugS.offset <= outputSize && debugS.size <= outputSize - debugS.offset);
		CHECK_TRUE(debugS.offset % 4 == 0);
		CHECK_TRUE(debugS.size == sizeof(RADCOBJ_DebugSIndexHeader) + sizeof(RADCOBJ_DebugSSection) + sizeof(RADCOBJ_DebugSSubsection));
		const u8* debugSData = output.data() + debugS.offset;
		RADCOBJ_DebugSIndexHeader debugSIndex = ReadTest<RADCOBJ_DebugSIndexHeader>(debugSData);
		CHECK_TRUE(debugSIndex.section_count == 1 && debugSIndex.subsection_count == 1);
		RADCOBJ_DebugSSection debugSSection = ReadTest<RADCOBJ_DebugSSection>(debugSData + sizeof(debugSIndex));
		CHECK_TRUE(debugSSection.section_number == 3 && debugSSection.subsection_base_idx == 0 && debugSSection.subsection_count == 1);
		RADCOBJ_DebugSSubsection debugSSubsection = ReadTest<RADCOBJ_DebugSSubsection>(debugSData + sizeof(debugSIndex) + sizeof(debugSSection));
		CHECK_TRUE(debugSSubsection.kind == 0xf1 && debugSSubsection.data_offset == 8 && debugSSubsection.data_size == 4);

		Vector<u8> firstOutput(output.begin(), output.begin() + outputSize);
		WorkManagerImpl workManager(4, TC("UbaTestRadObj"));
		RadObjWriter parallelWriter(logger, 2);
		CHECK_TRUE(parallelWriter.Prepare(original.data(), original.size(), TC("synthetic_parallel.obj")));
		Vector<u8> parallelOutput;
		parallelOutput.resize(size_t(parallelWriter.GetRequiredCapacity()));
		u64 parallelSize = 0;
		CHECK_TRUE(parallelWriter.WriteInPlace(parallelOutput.data(), parallelOutput.size(), parallelSize, TC("synthetic_parallel.obj"), &workManager));
		CHECK_TRUE(parallelSize == outputSize && memcmp(parallelOutput.data(), firstOutput.data(), outputSize) == 0);

		RadObjWriter secondWriter(logger, 2);
		CHECK_TRUE(secondWriter.Prepare(output.data(), outputSize, TC("synthetic.obj")));
		u64 secondSize = 0;
		CHECK_TRUE(secondWriter.WriteInPlace(output.data(), output.size(), secondSize, TC("synthetic.obj")));
		CHECK_TRUE(secondSize == outputSize && memcmp(output.data(), firstOutput.data(), outputSize) == 0);

		StringBuffer<> rawPath;
		rawPath.Append(testRootDir).Append(TCV("synthetic.obj"));
		FileAccessor rawFile(logger, rawPath.data);
		CHECK_TRUE(rawFile.CreateWrite());
		CHECK_TRUE(rawFile.Write(original.data(), original.size()));
		CHECK_TRUE(rawFile.Close());
		StringBuffer<> radObjPath;
		radObjPath.Append(testRootDir).Append(TCV("synthetic.obj"));
		FileAccessor radObjFile(logger, radObjPath.data);
		CHECK_TRUE(radObjFile.CreateWrite());
		CHECK_TRUE(radObjFile.Write(output.data(), outputSize));
		CHECK_TRUE(radObjFile.Close());
		return true;
	}

	UBA_TEST_IF(RadObj, NormalTypeSidecar, UBA_USE_RADCOBJ)
	{
		(void)subCtx;
		Vector<u8> original = MakeNormalTypeSidecarObj();
		RadObjWriter writer(logger, 2);
		CHECK_TRUE(writer.Prepare(original.data(), original.size(), TC("normal_types.obj")));
		Vector<u8> output;
		output.resize(size_t(writer.GetRequiredCapacity()));
		u64 outputSize = 0;
		CHECK_TRUE(writer.WriteInPlace(output.data(), output.size(), outputSize, TC("normal_types.obj")));
		CHECK_TRUE(outputSize <= output.size() && outputSize >= sizeof(RADCOBJ_Header));
		CHECK_TRUE(IsRadObj(output.data(), outputSize));
		RADCOBJ_Header header = ReadTest<RADCOBJ_Header>(output.data());
		CHECK_TRUE(header.version == RADCOBJ_VERSION && header.compressor.raw_size == original.size());
		CHECK_TRUE(CheckTypeSidecar(logger, output, outputSize, header, 258));

		u8* decoded = nullptr;
		u64 decodedSize = 0;
		CHECK_TRUE(DecodeRadObj(logger, output.data(), outputSize, decoded, decodedSize, TC("normal_types.obj")));
		auto decodedGuard = MakeGuard([decoded]() { free(decoded); });
		CHECK_TRUE(decodedSize == original.size());
		CHECK_TRUE(memcmp(decoded, original.data(), original.size()) == 0);

		StringBuffer<> rawPath;
		rawPath.Append(testRootDir).Append(TCV("normal_types.obj"));
		FileAccessor rawFile(logger, rawPath.data);
		CHECK_TRUE(rawFile.CreateWrite() && rawFile.Write(original.data(), original.size()) && rawFile.Close());
		StringBuffer<> outputPath;
		outputPath.Append(testRootDir).Append(TCV("normal_types.obj"));
		FileAccessor outputFile(logger, outputPath.data);
		CHECK_TRUE(outputFile.CreateWrite() && outputFile.Write(output.data(), outputSize) && outputFile.Close());
		return true;
	}
}
