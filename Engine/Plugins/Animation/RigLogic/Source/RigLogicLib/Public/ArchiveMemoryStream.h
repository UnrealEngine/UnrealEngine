// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef RIGLOGIC_MODULE_DISCARD
	#define RIGLOGICLIB_API
#endif  // RIGLOGIC_MODULE_DISCARD

#include "CoreMinimal.h"

#include "riglogic/RigLogic.h"

class FArchive;

/** Adapter that allows using an FArchive instance as a rl4::BoundedIOStream */
class FArchiveMemoryStream: public rl4::BoundedIOStream
{
public:
	RIGLOGICLIB_API explicit FArchiveMemoryStream(FArchive* Archive);

	RIGLOGICLIB_API trio::Result seek(std::uint64_t Position) override;
	RIGLOGICLIB_API std::uint64_t tell() override;
	RIGLOGICLIB_API trio::Result open() override;
	RIGLOGICLIB_API trio::Result close() override;
	RIGLOGICLIB_API trio::Result read(char* ReadToBuffer, size_t Size) override;
	RIGLOGICLIB_API trio::Result read(Writable* Destination, size_t Size) override;
	RIGLOGICLIB_API trio::Result write(const char* WriteFromBuffer, size_t Size) override;
	RIGLOGICLIB_API trio::Result write(Readable* Source, size_t Size) override;
	RIGLOGICLIB_API std::uint64_t size() override;

private:
	FArchive* Archive;
	int64 Origin;

};
