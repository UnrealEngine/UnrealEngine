// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/MemoryOps.h"
#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <TextStor.h>
#include <msctf.h>
#include "Microsoft/COMPointer.h"

class ITextInputMethodContext;

class FTextStoreACP : public ITextStoreACP, public ITfContextOwnerCompositionSink
{
public:
	FTextStoreACP(const TSharedRef<ITextInputMethodContext>& Context);
	virtual ~FTextStoreACP() = default;

	// IUnknown Interface Begin
	STDMETHODIMP			QueryInterface(REFIID riid, void **ppvObj) override;
	STDMETHODIMP_(ULONG)	AddRef(void) override;
	STDMETHODIMP_(ULONG)	Release(void) override;
	// IUnknown Interface End

	// ITextStoreACP Interface Begin
	STDMETHODIMP AdviseSink(__RPC__in REFIID riid, __RPC__in_opt IUnknown *punk, DWORD dwMask) override;
	STDMETHODIMP UnadviseSink(__RPC__in_opt IUnknown *punk) override;
	STDMETHODIMP RequestLock(DWORD dwLockFlags, HRESULT *phrSession) override;

	STDMETHODIMP GetStatus(__RPC__out TS_STATUS *pdcs) override;
	STDMETHODIMP GetEndACP(__RPC__out LONG *pacp) override;

	// Selection Methods
	STDMETHODIMP GetSelection(ULONG ulIndex, ULONG ulCount, __RPC__out_ecount_part(ulCount, *pcFetched) TS_SELECTION_ACP *pSelection, __RPC__out ULONG *pcFetched) override;
	STDMETHODIMP SetSelection(ULONG ulCount, __RPC__in_ecount_full(ulCount) const TS_SELECTION_ACP *pSelection) override;

	// Attributes Methods
	STDMETHODIMP RequestSupportedAttrs(DWORD dwFlags, ULONG cFilterAttrs, __RPC__in_ecount_full_opt(cFilterAttrs) const TS_ATTRID *paFilterAttrs) override;
	STDMETHODIMP RequestAttrsAtPosition(LONG acpPos, ULONG cFilterAttrs, __RPC__in_ecount_full_opt(cFilterAttrs) const TS_ATTRID *paFilterAttrs, DWORD dwFlags) override;
	STDMETHODIMP RequestAttrsTransitioningAtPosition(LONG acpPos, ULONG cFilterAttrs, __RPC__in_ecount_full_opt(cFilterAttrs) const TS_ATTRID *paFilterAttrs, DWORD dwFlags) override;
	STDMETHODIMP FindNextAttrTransition(LONG acpStart, LONG acpHalt, ULONG cFilterAttrs, __RPC__in_ecount_full_opt(cFilterAttrs) const TS_ATTRID *paFilterAttrs, DWORD dwFlags, __RPC__out LONG *pacpNext, __RPC__out BOOL *pfFound, __RPC__out LONG *plFoundOffset) override;
	STDMETHODIMP RetrieveRequestedAttrs(ULONG ulCount, __RPC__out_ecount_part(ulCount, *pcFetched) TS_ATTRVAL *paAttrVals, __RPC__out ULONG *pcFetched) override;

	// View Methods
	STDMETHODIMP GetActiveView(__RPC__out TsViewCookie *pvcView) override;
	STDMETHODIMP GetACPFromPoint(TsViewCookie vcView, __RPC__in const POINT *pt, DWORD dwFlags, __RPC__out LONG *pacp) override;
	STDMETHODIMP GetTextExt(TsViewCookie vcView, LONG acpStart, LONG acpEnd, __RPC__out RECT *prc, __RPC__out BOOL *pfClipped) override;
	STDMETHODIMP GetScreenExt(TsViewCookie vcView, __RPC__out RECT *prc) override;
	STDMETHODIMP GetWnd(TsViewCookie vcView, __RPC__deref_out_opt HWND *phwnd) override;

	// Plain Character Methods
	STDMETHODIMP GetText(LONG acpStart, LONG acpEnd, __RPC__out_ecount_part(cchPlainReq, *pcchPlainOut) WCHAR *pchPlain, ULONG cchPlainReq, __RPC__out ULONG *pcchPlainOut, __RPC__out_ecount_part(ulRunInfoReq, *pulRunInfoOut) TS_RUNINFO *prgRunInfo, ULONG ulRunInfoReq, __RPC__out ULONG *pulRunInfoOut, __RPC__out LONG *pacpNext) override;
	STDMETHODIMP QueryInsert(LONG acpInsertStart, LONG acpInsertEnd, ULONG cch, __RPC__out LONG *pacpResultStart, __RPC__out LONG *pacpResultEnd) override;
	STDMETHODIMP InsertTextAtSelection(DWORD dwFlags, __RPC__in_ecount_full(cch) const WCHAR *pchText, ULONG cch, __RPC__out LONG *pacpStart, __RPC__out LONG *pacpEnd, __RPC__out TS_TEXTCHANGE *pChange) override;
	STDMETHODIMP SetText(DWORD dwFlags, LONG acpStart, LONG acpEnd, __RPC__in_ecount_full(cch) const WCHAR *pchText, ULONG cch, __RPC__out TS_TEXTCHANGE *pChange) override;

	// Embedded Character Methods
	STDMETHODIMP GetEmbedded(LONG acpPos, __RPC__in REFGUID rguidService, __RPC__in REFIID riid, __RPC__deref_out_opt IUnknown **ppunk) override;
	STDMETHODIMP GetFormattedText(LONG acpStart, LONG acpEnd, __RPC__deref_out_opt IDataObject **ppDataObject) override;
	STDMETHODIMP QueryInsertEmbedded(__RPC__in const GUID *pguidService, __RPC__in const FORMATETC *pFormatEtc, __RPC__out BOOL *pfInsertable) override;
	STDMETHODIMP InsertEmbedded(DWORD dwFlags, LONG acpStart, LONG acpEnd, __RPC__in_opt IDataObject *pDataObject, __RPC__out TS_TEXTCHANGE *pChange) override;
	STDMETHODIMP InsertEmbeddedAtSelection(DWORD dwFlags, __RPC__in_opt IDataObject *pDataObject, __RPC__out LONG *pacpStart, __RPC__out LONG *pacpEnd, __RPC__out TS_TEXTCHANGE *pChange) override;
	// ITextStoreACP Interface End

	// ITfContextOwnerCompositionSink Interface Begin
	STDMETHODIMP OnStartComposition(__RPC__in_opt ITfCompositionView *pComposition, __RPC__out BOOL *pfOk) override;
	STDMETHODIMP OnUpdateComposition(__RPC__in_opt ITfCompositionView *pComposition, __RPC__in_opt ITfRange *pRangeNew) override;
	STDMETHODIMP OnEndComposition(__RPC__in_opt ITfCompositionView *pComposition) override;
	// ITfContextOwnerCompositionSink Interface End

private:
	// Reference count for IUnknown Implementation
	ULONG ReferenceCount;

	// Associated text context that genericizes interfacing with text editing widgets.
	const TSharedRef<ITextInputMethodContext> TextContext;

	struct FSupportedAttribute
	{
		FSupportedAttribute(const TS_ATTRID* const InId) : WantsDefault(false), Id(InId)
		{
			VariantInit(&(DefaultValue));
		}

		bool WantsDefault;
		const TS_ATTRID* const Id;
		VARIANT DefaultValue;
	};

	TArray<FSupportedAttribute> SupportedAttributes;

	struct FLockManager
	{
		FLockManager() : LockType(0), IsPendingLockUpgrade(false)
		{}

		DWORD LockType;
		bool IsPendingLockUpgrade;
	} LockManager;

public:
	struct FAdviseSinkObject
	{
		FAdviseSinkObject() : TextStoreACPSink(nullptr), SinkFlags(0) {}

		// Sink object for ITextStoreACP Implementation
		TComPtr<ITextStoreACPSink> TextStoreACPSink;

		TComPtr<ITextStoreACPServices> TextStoreACPServices;

		// Flags defining what events the sink object should be notified of.
		DWORD SinkFlags;
	} AdviseSinkObject;

	struct FComposition
	{
		FComposition() : TSFCompositionView(nullptr)
		{}

		// Composition view object for managing compositions.
		TComPtr<ITfCompositionView> TSFCompositionView;

	} Composition;

public:
	// Document manager object for managing contexts.
	TComPtr<ITfDocumentMgr> TSFDocumentManager;

	// Context object for pushing context on to document manager.
	TComPtr<ITfContext> TSFContext;

	// Context owner composition services object for terminating compositions.
	TComPtr<ITfContextOwnerCompositionServices> TSFContextOwnerCompositionServices;

	TfEditCookie TSFEditCookie;
};

#include "Windows/HideWindowsPlatformTypes.h"
