// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "uLang/Common/Misc/CRC.h"

namespace uLang
{

namespace
{

/// Helper class for computing the 32 bit CRC lookup table
/// We are using the CRC-32 polynomial 0x04c11db7 as used by zip, PHP etc.,
/// but are using a bit reversed which saves one bit shift
class CCRC32Table
{
public:

    CCRC32Table()
    {
        static constexpr uint32_t ReversedCrcPoly = 0xedb88320u; // = 0x04c11db7, bit reversed
        for (uint32_t Index = 0; Index < 256; ++Index)
        {
            uint32_t CRC = Index;
            for (uint32_t Bit = 8; Bit; --Bit)
            {
                if (CRC & 1)
                {
                    CRC = (CRC >> 1) ^ ReversedCrcPoly;
                }
                else
                {
                    CRC >>= 1;
                }
            }
            _Table[Index] = CRC;
        }
    }

    const uint32_t* GetTable() const { return _Table; }

private:
    uint32_t _Table[256];
};

const CCRC32Table CRC32Table;

}

const uint32_t* CCRC32::_Table = CRC32Table.GetTable();


}