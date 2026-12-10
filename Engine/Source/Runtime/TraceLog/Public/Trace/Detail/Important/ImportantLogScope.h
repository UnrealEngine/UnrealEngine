// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Defines.h"
#include "Trace/Config.h"

namespace UE {
namespace Trace {
namespace Private {
	
#if TRACE_PRIVATE_MINIMAL_ENABLED

////////////////////////////////////////////////////////////////////////////////
// Writes events in the important events format into the shared buffers. The
// uncached events written while the writer sends a connection's first events go
// to its temporary buffer instead (see Writer_AllocateConnectionEvent()).
class FImportantLogScope
{
public:
	template <typename EventType>
	AUTORTFM_OPEN static FImportantLogScope	Enter();
	template <typename EventType>
	AUTORTFM_OPEN static FImportantLogScope	Enter(uint32 ArrayDataSize);
	AUTORTFM_OPEN void						operator += (const FImportantLogScope&) const;
	const FImportantLogScope&	operator << (bool) const	{ return *this; }
	constexpr explicit			operator bool () const		{ return true; }

	template <typename FieldMeta, typename Type>
	struct FFieldSet;

private:
	template <typename EventType>
	AUTORTFM_OPEN static FImportantLogScope	EnterImpl(uint32 Size);
	AUTORTFM_OPEN static FImportantLogScope	EnterSharedBuffer(uint32 Uid, uint32 Size, bool bUncached);
	uint8*						Ptr;
	int32						BufferOffset;
	int32						AuxCursor;
	bool						bInSharedBuffer;
};

#else

class FImportantLogScope
{
public:
	template <typename EventType>
	static FImportantLogScope	Enter() { return FImportantLogScope(); }
	template <typename EventType>
	static FImportantLogScope	Enter(uint32 ArrayDataSize) { return FImportantLogScope(); }
	void						operator += (const FImportantLogScope&) const;
	const FImportantLogScope&	operator << (bool) const	{ return *this; }
	constexpr explicit			operator bool () const		{ return true; }

	template <typename FieldMeta, typename Type>
	struct FFieldSet;
};

#endif // TRACE_PRIVATE_MINIMAL_ENABLED
	
} // namespace Private
} // namespace Trace
} // namespace UE

