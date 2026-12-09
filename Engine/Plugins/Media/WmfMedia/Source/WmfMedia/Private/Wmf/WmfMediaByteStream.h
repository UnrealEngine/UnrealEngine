// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WmfMediaCommon.h"

#if WMFMEDIA_SUPPORTED_PLATFORM

#include "Windows/AllowWindowsPlatformTypes.h"


/**
 * Implements a wrapper for media source data that is played from memory.
 */
class FWmfMediaByteStream
	: public IMFAsyncCallback
	, public IMFByteStream
{
public:

	/**
	 * Creates and initializes a new instance from the specified buffer.
	 *
	 * @param InArchive The archive to stream from.
	 */
	FWmfMediaByteStream(const TSharedRef<FArchive, ESPMode::ThreadSafe>& InArchive);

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

private:

	/** Hidden destructor. */
	virtual ~FWmfMediaByteStream();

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


#include "Windows/HideWindowsPlatformTypes.h"

#endif //WMFMEDIA_SUPPORTED_PLATFORM
