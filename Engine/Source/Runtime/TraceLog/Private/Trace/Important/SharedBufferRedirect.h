// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Trace/Config.h"
#include "Trace/Detail/Transport.h"
#include "Trace/Detail/Protocol.h"
#include <cstdint>
#include <cstring>

#if TRACE_PRIVATE_MINIMAL_ENABLED

namespace UE {
namespace Trace {
namespace Private {

extern void Writer_SendDataNoInstr(uint32 ThreadId, uint8* __restrict Data, uint32 Size);

////////////////////////////////////////////////////////////////////////////////
// Redirect this threads shared buffer writes to a temporay buffer. Used to send
// fundamental events out-of-line on new connections.
// Creating a redirect stores any previous active redirects and restores once it 
// goes out of scope. It's up to the caller to nest lifetimes correctly.
class FSharedBufferRedirect
{
public:
					FSharedBufferRedirect();
					~FSharedBufferRedirect();
	uint8*			Allocate(uint32 Uid, uint32 Size);

private:
	void			Flush();

	// The packet's data fits in UE_TRACE_BLOCK_SIZE so that it can be encoded, see
	// Writer_SendDataNoInstr(). Space is kept for the packet header ahead of the data.
	static constexpr uint32 BufferSize = UE_TRACE_BLOCK_SIZE;
	static_assert(sizeof(FTidPacket) + BufferSize <= UINT16_MAX, "The packet size must fit in FTidPacket::PacketSize");
	FSharedBufferRedirect* Prev;
	uint32			Used = 0;
	uint8			Data[sizeof(FTidPacket) + BufferSize];
};

static thread_local FSharedBufferRedirect* GSharedBufferRedirect; // = nullptr

////////////////////////////////////////////////////////////////////////////////
inline FSharedBufferRedirect::FSharedBufferRedirect()
: Prev(GSharedBufferRedirect)
{
	GSharedBufferRedirect = this;
}

////////////////////////////////////////////////////////////////////////////////
inline FSharedBufferRedirect::~FSharedBufferRedirect()
{
	GSharedBufferRedirect = Prev;
	Flush();
}

////////////////////////////////////////////////////////////////////////////////
inline uint8* FSharedBufferRedirect::Allocate(uint32 Uid, uint32 Size)
{
	const uint32 AllocSize = sizeof(FImportantEventHeader) + Size;
	if (AllocSize > BufferSize)
	{
		return nullptr;
	}

	if (Used + AllocSize > BufferSize)
	{
		Flush();
	}

	uint8* Out = Data + sizeof(FTidPacket) + Used;
	Used += AllocSize;

	const uint16 Header[] = { uint16(Uid), uint16(Size) };
	memcpy(Out, Header, sizeof(Header)); /* FImportantEventHeader::Uid,Size */
	Out += sizeof(Header);

	// The buffer is reused for each packet, and the aux data may not fill the
	// space that was reserved for it.
	memset(Out, 0, Size);
	return Out;
}

////////////////////////////////////////////////////////////////////////////////
inline void FSharedBufferRedirect::Flush()
{
	if (Used == 0)
	{
		return;
	}

	// Uncached events emitted while sending (ex. by the IO callbacks) would be
	// written into the data being sent, so they go to the shared buffers instead.
	FSharedBufferRedirect* Active = GSharedBufferRedirect;
	GSharedBufferRedirect = nullptr;
	Writer_SendDataNoInstr(ETransportTid::Importants, Data + sizeof(FTidPacket), Used);
	GSharedBufferRedirect = Active;

	Used = 0;
}

}}}

#endif // UE_TRACE_MINIMAL_ENABLED
