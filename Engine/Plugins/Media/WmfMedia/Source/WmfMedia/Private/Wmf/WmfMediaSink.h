// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WmfMediaCommon.h"

#if WMFMEDIA_SUPPORTED_PLATFORM

#include "CoreTypes.h"
#include "HAL/CriticalSection.h"

class FWmfMediaStreamSink;
struct ID3D11DeviceContext;
struct ID3D11Device;


/**
 * Implements a media sink object for the WMF pipeline.
 */
class FWmfMediaSink
	: public IMFClockStateSink
	, public IMFGetService
	, public IMFMediaSink
	, public IMFRateSupport
{
public:

	/** Default constructor. */
	FWmfMediaSink();

public:

	/**
	 * Initialize this sink.
	 *
	 * @param InStreamSink The stream sink to use for the fixed stream.
	 * @return true on success, false otherwise.
	 */
	bool Initialize(TComPtr<FWmfMediaStreamSink> InStreamSink);

public:

	//~ IMFClockStateSink interface

	STDMETHODIMP OnClockPause(MFTIME hnsSystemTime) override;
	STDMETHODIMP OnClockRestart(MFTIME hnsSystemTime) override;
	STDMETHODIMP OnClockSetRate(MFTIME hnsSystemTime, float flRate) override;
	STDMETHODIMP OnClockStart(MFTIME hnsSystemTime, LONGLONG llClockStartOffset) override;
	STDMETHODIMP OnClockStop(MFTIME hnsSystemTime) override;

public:

	//~ IMFGetService interface

	STDMETHODIMP GetService(__RPC__in REFGUID guidService, __RPC__in REFIID riid, __RPC__deref_out_opt LPVOID* ppvObject) override;

public:

	// ~IMFMediaSink interface

	STDMETHODIMP AddStreamSink(DWORD dwStreamSinkIdentifier, __RPC__in_opt IMFMediaType* pMediaType, __RPC__deref_out_opt IMFStreamSink** ppStreamSink) override;
	STDMETHODIMP GetCharacteristics(__RPC__out DWORD* pdwCharacteristics) override;
	STDMETHODIMP GetPresentationClock(__RPC__deref_out_opt IMFPresentationClock** ppPresentationClock) override;
	STDMETHODIMP GetStreamSinkById(DWORD dwIdentifier, __RPC__deref_out_opt IMFStreamSink** ppStreamSink) override;
	STDMETHODIMP GetStreamSinkByIndex(DWORD dwIndex, __RPC__deref_out_opt IMFStreamSink** ppStreamSink) override;
	STDMETHODIMP GetStreamSinkCount(__RPC__out DWORD* pcStreamSinkCount) override;
	STDMETHODIMP RemoveStreamSink(DWORD dwStreamSinkIdentifier) override;
	STDMETHODIMP SetPresentationClock(__RPC__in_opt IMFPresentationClock* pPresentationClock) override;
	STDMETHODIMP Shutdown() override;

public:

	//~ IMFRateSupport interface

	STDMETHODIMP GetFastestRate(MFRATE_DIRECTION eDirection, BOOL fThin, _Out_ float* pflRate) override;
	STDMETHODIMP GetSlowestRate(MFRATE_DIRECTION eDirection, BOOL fThin, _Out_ float* pflRate) override;
	STDMETHODIMP IsRateSupported(BOOL fThin, float flRate, __RPC__inout_opt float* pflNearestSupportedRate) override;

public:

	//~ IUnknown interface

	STDMETHODIMP_(ULONG) AddRef() override;
	STDMETHODIMP QueryInterface(REFIID RefID, void** Object) override;
	STDMETHODIMP_(ULONG) Release() override;

	ID3D11DeviceContext* GetImmediateContext() const { return D3DImmediateContext; }
	ID3D11Device* GetDevice() const { return D3D11Device; }

private:

	/** Hidden destructor (this class is reference counted). */
	virtual ~FWmfMediaSink();

	bool CreateDXGIManagerAndDevice();

private:

	/** Critical section for synchronizing access to this sink. */
	FCriticalSection CriticalSection;

	/** Holds a reference counter for this instance. */
	int32 RefCount;

	/** The presentation clock used by this sink. */
	TComPtr<IMFPresentationClock> PresentationClock;

	/** The stream sink. */
	TComPtr<FWmfMediaStreamSink> StreamSink;

	/** Support for Hardware Accelerated **/
	TComPtr<IMFDXGIDeviceManager> DXGIManager;
	TComPtr<ID3D11Device> D3D11Device;
	TComPtr<ID3D11DeviceContext> D3DImmediateContext;
};

#endif
