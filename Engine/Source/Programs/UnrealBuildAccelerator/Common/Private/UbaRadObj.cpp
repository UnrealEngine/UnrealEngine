// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaRadObj.h"
#include "UbaPlatform.h"
#include "UbaLogger.h"

#if UBA_USE_RADCOBJ
#include <oodle2.h>
#endif

namespace uba
{
	bool IsRadObj(const void* data, u64 size)
	{
#if UBA_USE_RADCOBJ
		return radcobj_match_magic(data, size) != 0;
#else
		return false;
#endif
	}

	namespace
	{
		constexpr u32 RadObjSegmentSize = 512 * 1024;

#if UBA_USE_RADCOBJ
		uint64_t RadObjCompressionBound(void*, uint64_t size)
		{
			OO_SINTa bound = OodleLZ_GetCompressedBufferSizeNeeded(OodleLZ_Compressor_Kraken, OO_SINTa(size));
			return bound > 0 ? uint64_t(bound) : 0;
		}

		uint64_t RadObjDecodeScratch(void*, uint64_t)
		{
			// The stream is self-describing and may use any Oodle codec/segment size.
			OO_S32 scratchSize = OodleLZDecoder_MemorySizeNeeded(OodleLZ_Compressor_Invalid, -1);
			return scratchSize > 0 ? uint64_t(scratchSize) : UINT64_MAX;
		}

		uint64_t EncodeRadObjSegment(void*, void* dst, uint64_t dstSize, const void* src, uint64_t srcSize)
		{
			OO_SINTa written = OodleLZ_Compress(OodleLZ_Compressor_Kraken, src, OO_SINTa(srcSize), dst, OodleLZ_CompressionLevel_Normal, nullptr, nullptr, nullptr, nullptr, 0);
			return written > 0 ? uint64_t(written) : 0;
		}

		uint64_t DecodeRadObjSegment(void*, void* dst, uint64_t dstSize, const void* src, uint64_t srcSize, void* scratch, uint64_t scratchSize)
		{
			OO_SINTa written = OodleLZ_Decompress(src, OO_SINTa(srcSize), dst, OO_SINTa(dstSize),
												  OodleLZ_FuzzSafe_Yes, OodleLZ_CheckCRC_No, OodleLZ_Verbosity_None,
												  nullptr, 0, nullptr, nullptr, scratch, OO_SINTa(scratchSize), OodleLZ_Decode_Unthreaded);
			return written > 0 ? uint64_t(written) : 0;
		}

		const RADCOBJ_Compressor RadObjCompressor = []()
		{
			RADCOBJ_Compressor compressor{};
			compressor.bound    = RadObjCompressionBound;
			compressor.scratch  = RadObjDecodeScratch;
			compressor.decode   = DecodeRadObjSegment;
			compressor.encode   = EncodeRadObjSegment;
			compressor.sdk_type = RADCOBJ_SDK_OODLE2;
			return compressor;
		}();
#endif

		void* AllocateRadObjScratch(void*, size_t size)
		{
			return malloc(size);
		}
		void FreeRadObjScratch(void*, void* memory)
		{
			free(memory);
		}

		bool ValidateRadObj(Logger& logger, const void* data, u64 size, RADCOBJ_Header& header, const tchar* hint)
		{
#if UBA_USE_RADCOBJ
			if (const char* error = radcobj_validate(data, size, &header))
			{
				return logger.Error(TC("RADCOBJ validation failed for %s: %hs"), hint, error);
			}
			return true;
#else
			header = {};
			return logger.Error(TC("radcobj validation is not available for this host platform (%s)"), hint);
#endif
		}
	}

	bool DecodeRadObj(Logger& logger, const void* data, u64 size, u8*& outData, u64& outSize, const tchar* hint)
	{
		outData = nullptr;
		outSize = 0;
#if UBA_USE_RADCOBJ
		RADCOBJ_Header header;
		if (!ValidateRadObj(logger, data, size, header, hint))
		{
			return false;
		}

		const RADCOBJ_CompressorInfo& info = header.compressor;
		u8* decoded = static_cast<u8*>(malloc(size_t(Max<u64>(info.raw_size, 1))));
		if (!decoded)
		{
			return logger.Error(TC("Failed to allocate %llu bytes for RADCOBJ %s"), info.raw_size, hint);
		}

		auto decodedGuard = MakeGuard([decoded]() { free(decoded); });
		RADCOBJ_Allocator allocator = {nullptr, AllocateRadObjScratch, FreeRadObjScratch};
		if (const char* error = radcobj_decode(&RadObjCompressor, data, size, decoded, info.raw_size, &allocator))
		{
			return logger.Error(TC("RADCOBJ decode failed for %s: %hs"), hint, error);
		}

		outData = decoded;
		outSize = info.raw_size;
		decodedGuard.Cancel();

		return true;
#else
		return logger.Error(TC("radcobj decoding is not available for this host platform (%s)"), hint);
#endif
	}

	struct RadObjWriter::Impl
	{
		explicit Impl(Logger& inLogger) : logger(inLogger) {}

		Logger&    logger;
		Vector<u8> encoded;
		u64        requiredCapacity = 0;
		bool       prepared = false;

		bool Prepare(const void* data, u64 size, const tchar* hint)
		{
			prepared = false;
			requiredCapacity = 0;
			encoded.clear();
#if UBA_USE_RADCOBJ
			if (!data || size == 0 || size > std::numeric_limits<size_t>::max())
			{
				return logger.Error(TC("Invalid object input for RADCOBJ encoding (%s)"), hint);
			}

			if (IsRadObj(data, size))
			{
				RADCOBJ_Header header;
				if (!ValidateRadObj(logger, data, size, header, hint))
				{
					return false;
				}

				// object is already encoded copy it to the encoed buffer
				encoded.resize(size_t(size));
				memcpy(encoded.data(), data, size_t(size));
				requiredCapacity = size;
			}
			else
			{
				// let the obj encoder allocate directly into the writer-owned buffer
				RADCOBJ_Allocator allocator = {
					&encoded,
					[](void* user, size_t capacity) -> void*
					{
						auto& buffer = *static_cast<Vector<u8>*>(user);
						buffer.resize(capacity);
						return buffer.data();
					},
					[](void* user, void*) { static_cast<Vector<u8>*>(user)->clear(); }
				};
				void* output = nullptr;
				uint64_t written = 0;
				if (const char* error = radcobj_encode(&RadObjCompressor, RadObjSegmentSize, data, size, &output, &written, &allocator))
				{
					encoded.clear();
					return logger.Error(TC("radcobj.lib failed to encode %s: %hs"), hint, error);
				}
				UBA_ASSERT(output == encoded.data());

				// release unused tail
				encoded.resize(size_t(written));

				requiredCapacity = written;
			}
			prepared = true;
			return true;
#else
			return logger.Error(TC("radcobj encoding is not available for this host platform (%s)"), hint);
#endif
		}

		bool WriteInPlace(void* output, u64 capacity, u64& outSize, const tchar* hint)
		{
			outSize = 0;

			if (!prepared)
			{
				return logger.Error(TC("RADCOBJ writer was not prepared for %s"), hint);
			}

			if (output == nullptr || capacity < requiredCapacity)
			{
				return logger.Error(TC("RADCOBJ buffer for %s needs %llu bytes, but only has %llu"), hint, requiredCapacity, capacity);
			}

			memcpy(output, encoded.data(), size_t(requiredCapacity));
			outSize = requiredCapacity;

			return true;
		}
	};

	RadObjWriter::RadObjWriter(Logger& logger) : m_impl(new Impl(logger)) {}

	RadObjWriter::~RadObjWriter()
	{
		delete m_impl;
	}

	bool RadObjWriter::Prepare(const void* data, u64 size, const tchar* hint)
	{
		return m_impl->Prepare(data, size, hint);
	}

	u64 RadObjWriter::GetRequiredCapacity() const
	{
		return m_impl->requiredCapacity;
	}

	bool RadObjWriter::WriteInPlace(void* data, u64 capacity, u64& outSize, const tchar* hint, WorkManager* workManager)
	{
		(void)workManager;
		return m_impl->WriteInPlace(data, capacity, outSize, hint);
	}
}
