// 
// The MIT License (MIT)
// 
// Copyright (c) 2024 Advanced Micro Devices, Inc.,
// Fatalist Development AB (Avalanche Studio Group),
// and Miguel Petersen.
// 
// All Rights Reserved.
// 
// Permission is hereby granted, free of charge, to any person obtaining a copy 
// of this software and associated documentation files (the "Software"), to deal 
// in the Software without restriction, including without limitation the rights 
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies 
// of the Software, and to permit persons to whom the Software is furnished to do so, 
// subject to the following conditions:
// 
// The above copyright notice and this permission notice shall be included in all 
// copies or substantial portions of the Software.
// 
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, 
// INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR 
// PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE 
// FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, 
// ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
// 

#pragma once

#include "CoreMinimal.h"

#include "../DXStream.h"

/// Bit stream reader
struct LLVMBitStreamWriter {
    template<typename T>
    using ChunkType = std::conditional_t<(sizeof(T) > 4), uint64_t, uint32_t>;

	// UE Change Begin
	static constexpr uint32_t GBitStreamWordBits = 64;
	static constexpr uint32_t GBitStreamChar6Width = 6;
	// UE Change End

    /// Position within the stream
    struct Position {
        /// Determinet the dword delta
        /// \param lhs left hand position
        /// \param rhs right hand position
        /// \return dword count
        static uint64_t DWord(const Position& lhs, const Position& rhs) {
            // UE Change Begin
            checkfSlow(lhs.bitOffset % 32 == 0, TEXT("LHS bit offset not aligned"));
            checkfSlow(rhs.bitOffset % 32 == 0, TEXT("RHS bit offset not aligned"));
            // UE Change End
            uint64_t a = lhs.offset * (sizeof(uint64_t) / sizeof(uint32_t)) + lhs.bitOffset / 32;
            uint64_t b = rhs.offset * (sizeof(uint64_t) / sizeof(uint32_t)) + rhs.bitOffset / 32;
            return b - a;
        }

        uint64_t offset;
        uint8_t bitOffset;
    };

	// UE Change Begin
	struct FCursor {
		FORCEINLINE explicit FCursor(LLVMBitStreamWriter& InWriter) : Writer(InWriter) {
			Open();
		}

		FORCEINLINE void Open() {
			Ptr = Writer.ptr;
			Word = *Ptr;
			BitOffset = Writer.bitOffset;
		}

		FORCEINLINE void Commit() {
			*Ptr = Word;
			Writer.ptr = Ptr;
			Writer.bitOffset = static_cast<uint8_t>(BitOffset);
		}

		FORCEINLINE void Variable(uint64_t Value, uint32_t Count) {
			checkfSlow(Count == GBitStreamWordBits || Value < (1ull << Count), TEXT("Value exceeds fixed-width field capacity"));

			const uint32_t Available = GBitStreamWordBits - BitOffset;
			Word |= Value << BitOffset;

			// Fits?
			if (LIKELY(Count < Available)) {
				BitOffset += Count;
				return;
			}

			// Spill into the next word
			*Ptr = Word;
			Ptr = Writer.stream.NextWord64();
			Word = (Count > Available) ? (Value >> Available) : 0;
			BitOffset = Count - Available;
		}

		FORCEINLINE void VBR(uint64_t Value, uint32_t Width) {
			const uint8_t ContinuationBit = static_cast<uint8_t>(1u << (Width - 1));
			const uint64_t Mask = static_cast<uint64_t>(ContinuationBit) - 1;

			// Single chunk?
			if (LIKELY(Value <= Mask)) {
				Variable(Value, Width);
				return;
			}

			uint64_t Packed = 0;
			uint32_t PackedBits = 0;
			for (;;) {
				const uint64_t Chunk = Value & Mask;
				Value >>= Width - 1;

				// Last chunk?
				if (!Value) {
					Packed |= Chunk << PackedBits;
					PackedBits += Width;
					break;
				}

				Packed |= (Chunk | ContinuationBit) << PackedBits;
				PackedBits += Width;

				// Field full?
				if (PackedBits + Width > GBitStreamWordBits) {
					Variable(Packed, PackedBits);
					Packed = 0;
					PackedBits = 0;
				}
			}

			Variable(Packed, PackedBits);
		}

		FORCEINLINE void Char6(char Ch) {
			Variable(EncodeChar6(Ch), GBitStreamChar6Width);
		}

		/** Writer receiving the committed state */
		LLVMBitStreamWriter& Writer;

		/** Qword being assembled */
		uint64_t Word{0};

		/** Stream slot of the qword being assembled */
		uint64_t* Ptr{nullptr};

		/** Bits used in the qword being assembled */
		uint32_t BitOffset{0};
	};
	// UE Change End

    LLVMBitStreamWriter(DXStream& stream) : stream(stream) {
        ptr = stream.NextWord64();
    }

    /// Add the DXIL header
    ///   ! Must be run before all other operations
    void AddHeaderValidation() {
        constexpr uint32_t kMagic =
            ('B' << 0) |
            ('C' << 8) |
            (0x0 << 16) |
            (0xC << 20) |
            (0xE << 24) |
            (0xD << 28);

        // Write header
        Variable(kMagic, 32);
    }

    /// Write a fixed type
    /// \tparam T type to be used
    /// \param value value to be written
    /// \param fixedWidth bit width of this type
    template<typename T>
    Position Fixed(T value, uint8_t fixedWidth = sizeof(T) * 8) {
        // UE Change
        checkfSlow(fixedWidth <= 64, TEXT("Fixed width must be less or equal to 64 bits"));
        return Variable<T>(value, fixedWidth);
    }

    /// Patch a fixed type at given position
    /// \tparam T type to be used
    /// \param value value to be written
    /// \param fixedWidth bit width of this type
    template<typename T>
    void FixedPatch(const Position& position, T value, uint8_t fixedWidth = sizeof(T) * 8) {
        // UE Change
        checkfSlow(fixedWidth <= 64, TEXT("Fixed width must be less or equal to 64 bits"));
        return VariablePatch<T>(position, value, fixedWidth);
    }

    /// Consume a fixed enum type
    /// \tparam T type to be used, underlying type also used for expansion
    /// \param value value to be written
    /// \param fixedWidth bit width of this type
    template<typename T>
    Position FixedEnum(T value, uint8_t fixedWidth = sizeof(T) * 8) {
        // UE Change
        checkfSlow(fixedWidth <= 64, TEXT("Enum width must be less or equal to 64 bits"));
        return Variable(static_cast<std::underlying_type_t<T>>(value), fixedWidth);
    }

    /// Write a variable width value
    ///   Given N bits, 0..N-1 contains accumulated chunk. Bit N-1 indicates next chunk.
    /// \tparam T type to be used
    /// \param value the value to be written
    /// \param bitWidth the bit width of each chunk
    // UE Change Begin
    template<typename T>
	void VBR(T value, uint8_t bitWidth) {
		FCursor Cursor(*this);
		Cursor.VBR(static_cast<uint64_t>(value), bitWidth);
		Cursor.Commit();
	}
	// UE Change End

    /// Encode a signed LLVM value
    static uint64_t EncodeSigned(int64_t value) {
        int64_t shl = value << 1;
        return (value < 0) ? ((-shl) | 0x1) : shl;
    }

	/// Align the stream to 32 bits
	void AlignDWord() {
    	if (bitOffset % 32 == 0) {
    		return;
    	}

    	// On dword boundary?
    	if (bitOffset < 32) {
    		bitOffset = 32;
    	} else {
    		ptr = stream.NextWord64();
    		bitOffset = 0;
    	}
    }

	// UE Change Begin
	/// Align the stream to 8 bits
	void AlignByte() {
    	if (bitOffset % 8 == 0) {
    		return;
    	}

    	bitOffset = (bitOffset + 8) & ~7;

    	if (bitOffset >= 64) {
    		ptr = stream.NextWord64();
    		bitOffset = 0;
    	}
    }
	// UE Change End

    // UE Change Begin
    /// Write a set of dwords
    ///  ! Must be aligned beforehand
    /// \param data dword data
    /// \param dwordCount number of words
    Position WriteDWord(const uint8_t* data, uint32_t dwordCount) {
        const auto* dwordData = reinterpret_cast<const uint32_t*>(data);

        Position anchor = Pos();

        // Must be aligned
        checkfSlow(bitOffset % 32 == 0, TEXT("Unaligned dword write"));

        // Any to write?
        if (!dwordCount) {
            return anchor;
        }

    	// Edge case to simplify alignment logic
    	if (dwordCount == 1) {
    		Fixed(dwordData[0]);
    		return anchor;
    	}

    	// Fill out the current qword
        // On intermediate dword boundary? (i.e., 32)
        if (bitOffset != 0) {
            *ptr |= static_cast<uint64_t>(dwordData[0]) << 32u;

            // Next!
            dwordData++;
            dwordCount--;
        } else {
        	*ptr |= static_cast<uint64_t>(dwordData[0]);
        	*ptr |= static_cast<uint64_t>(dwordData[1]) << 32u;

        	// Next!
        	dwordData += 2;
        	dwordCount -= 2;
        }

        // Is the result going to be aligned?
        const bool isAligned = dwordCount % 2 == 0;

        // Write all missing words
        stream.AppendData(dwordData, dwordCount * sizeof(uint32_t));

    	// If aligned, write out the next 64 bits
    	if (isAligned)
    	{
    		ptr = stream.NextWord64();
    		bitOffset = 0;
    	}
	    else
	    {
	    	// Align it
	    	stream.Append(static_cast<uint32_t>(0));

	    	// Otherwise, we resume where we left off
	    	// As it's at least dword aligned, we can take the last aligned qword, and bit-offset by 32
	    	uint64_t lastQWordOffset = (stream.GetOffset() - 1) / sizeof(uint64_t);
	    	ptr = stream.GetMutableDataAt<uint64_t>(lastQWordOffset * sizeof(uint64_t));
	    	bitOffset = 32;
	    }

        return anchor;
    }
    // UE Change End

	// UE Change Begin
	static uint8_t EncodeChar6(char ch) {
        uint8_t encoded;
        if (ch >= 'a' && ch <= 'z') {
            encoded = (ch - 'a') + 0;
        } else if (ch >= 'A' && ch <= 'Z') {
            encoded = (ch - 'A') + 26;
        } else if (ch >= '0' && ch <= '9') {
            encoded = (ch - '0') + 52;
        } else if (ch == '.') {
            encoded = 62;
        } else if (ch == '_') {
            encoded = 63;
        } else {
            checkfSlow(false, TEXT("Invalid char6 encoding"));
            encoded = 0;
        }

		return encoded;
	}

	void Char6(char ch) {
		Variable<uint8_t>(EncodeChar6(ch), GBitStreamChar6Width);
	}
	// UE Change End

    /// Write a variable width data type
    /// \tparam T type to be used
    /// \param value value to be written
    /// \param count bit count
    template<typename T>
    Position Variable(const T& value, uint8_t count) {
        Position anchor = Pos();

		// UE Change Begin
		FCursor Cursor(*this);
		Cursor.Variable(static_cast<uint64_t>(value), count);
		Cursor.Commit();
		// UE Change End

        return anchor;
    }

    /// Write a variable width data type at given position
    /// \tparam T type to be used
    /// \param value value to be written
    /// \param count bit count
    template<typename T>
    void VariablePatch(const Position& position, const T& value, uint8_t count) {
        uint8_t available = 64u - position.bitOffset;

        uint64_t* patchPtr = stream.GetMutableData<uint64_t>() + position.offset;

        if (count > available) {
            *patchPtr |= static_cast<uint64_t>(value) << position.bitOffset;
            patchPtr++;
            *patchPtr |= static_cast<uint64_t>(value) >> available;
        } else if (count == available) {
            *patchPtr |= static_cast<uint64_t>(value) << position.bitOffset;
        } else {
            *patchPtr |= static_cast<uint64_t>(value) << position.bitOffset;
        }
    }

    /// Close this writer
    void Close() {
        const uint8_t wordCount = 2u - (bitOffset + 31) / 32;
        stream.Resize(static_cast<uint32_t>(stream.GetByteSize() - sizeof(uint32_t) * wordCount));
    }

    /// Get the position of this writer
    Position Pos() const {
        return Position{
            .offset = static_cast<uint64_t>(ptr - stream.GetData<uint64_t>()),
            .bitOffset = bitOffset
        };
    }

private:
    /// Underlying stream
    DXStream& stream;

    /// Current word64
    uint64_t* ptr{nullptr};

    /// Current bit offset
    uint8_t bitOffset{0};
};
