// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MfMediaPrivate.h"

#if MFMEDIA_SUPPORTED_PLATFORM

#include "CoreTypes.h"
#include "Templates/SharedPointer.h"

#if PLATFORM_MICROSOFT
	#include "Microsoft/AllowMicrosoftPlatformTypes.h"
#endif

class FArchive;


/**
 * Implements a wrapper for media source data that is played from memory.
 */
class FMfMediaByteStream
	: public IMFAsyncCallback
	, public IMFByteStream
{
public:

	/**
	 * Creates and initializes a new instance from the specified buffer.
	 *
	 * @param InArchive The archive to stream from.
	 */
	FMfMediaByteStream(const TSharedRef<FArchive, ESPMode::ThreadSafe>& InArchive);

public:

	//~ IMFAsyncCallback interface

	STDMETHODIMP_(ULONG) AddRef() override;
	STDMETHODIMP GetParameters(unsigned long*, unsigned long*) override;
	STDMETHODIMP Invoke(IMFAsyncResult* AsyncResult) override;
	STDMETHODIMP QueryInterface(REFIID RefID, void** Object) override;
	STDMETHODIMP_(ULONG) Release() override;

public:

	//~ IMFByteStream interface

	STDMETHODIMP BeginRead(BYTE* pb, ULONG cb, IMFAsyncCallback* pCallback, IUnknown* punkState) override;
	STDMETHODIMP BeginWrite(const BYTE* pb, ULONG cb, IMFAsyncCallback* pCallback, IUnknown* punkState) override;
	STDMETHODIMP Close() override;
	STDMETHODIMP EndRead(IMFAsyncResult* pResult, ULONG* pcbRead) override;
	STDMETHODIMP EndWrite(IMFAsyncResult* pResult, ULONG* pcbWritten) override;
	STDMETHODIMP Flush() override;
	STDMETHODIMP GetCapabilities(DWORD* pdwCapabilities) override;
	STDMETHODIMP GetCurrentPosition(QWORD* pqwPosition) override;
	STDMETHODIMP GetLength(QWORD* pqwLength) override;
	STDMETHODIMP IsEndOfStream(BOOL* pfEndOfStream) override;
	STDMETHODIMP Read(BYTE* pb, ULONG cb, ULONG* pcbRead) override;
	STDMETHODIMP Seek(MFBYTESTREAM_SEEK_ORIGIN SeekOrigin, LONGLONG qwSeekOffset, DWORD dwSeekFlags, QWORD* pqwCurrentPosition) override;
	STDMETHODIMP SetLength(QWORD qwLength) override;
	STDMETHODIMP SetCurrentPosition(QWORD qwPosition) override;
	STDMETHODIMP Write(const BYTE* pb, ULONG cb, ULONG* pcbWritten) override;

protected:

	/** Hidden destructor. */
	virtual ~FMfMediaByteStream() = default;

protected:

	/**
	 * Open media source from a byte stream.
	 *
	 * @param Archive The archive holding the media data.
	 * @param OriginalUrl The original URL of the media that was loaded into the buffer.
	 * @return true if the media was opened, false otherwise.
	 * @see OpenUrl
	 */
	bool OpenArchive(const TSharedRef<FArchive, ESPMode::ThreadSafe>& Archive, const FString& OriginalUrl);

	/**
	 * Open media source from a file or internet URL.
	 *
	 * @param Url The URL of the media to open (file name or web address).
	 * @return true if the media was opened, false otherwise.
	 * @see OpenArchive
	 */
	bool OpenUrl(const FString& Url);

private:

	/** Whether the stream is currently being read asynchronously. */
	bool AsyncReadInProgress;

	/** Holds the archive to stream from. */
	TSharedRef<FArchive, ESPMode::ThreadSafe> Archive;

	/** Critical section for locking access to this class. */
	mutable FCriticalSection CriticalSection;

	/** Holds a reference counter for this instance. */
	int32 RefCount;
};


#if PLATFORM_MICROSOFT
#include "Microsoft/HideMicrosoftPlatformTypes.h"
#endif

#endif //MFMEDIA_SUPPORTED_PLATFORM
