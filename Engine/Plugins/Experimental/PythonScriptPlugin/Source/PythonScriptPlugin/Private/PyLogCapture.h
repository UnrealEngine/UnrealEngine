// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IncludePython.h"

#if WITH_PYTHON

#include "Templates/UniquePtr.h"

class UFunction;
class FPythonLogCaptureIdleTest;

namespace PyLogCapture
{

PyObject* GetContext(PyObject* InSelf, PyObject* InArgs);
PyObject* CreateCapture(PyObject* InSelf, PyObject* InArgs, PyObject* InKwds);
PyObject* OpenSession(PyObject* InSelf, PyObject* InArgs);
PyObject* CloseSession(PyObject* InSelf, PyObject* InSession);
PyObject* SnapshotSession(PyObject* InSelf, PyObject* InSession);
void Shutdown();
void Initialize();
bool HasOpenSessions();

/** Attributes logs emitted during a Python call to the capture_logs() block the caller is in.
 * Does nothing unless a capture is open. Tasks retain a native handle through inherited context;
 * the Python scope owns the bounded session and decides when it closes. Only entry reads Python
 * state. Worker logging and handle destruction use native data exclusively. */
class FCallScope
{
public:

	explicit FCallScope(const UFunction* InFunction);
	explicit FCallScope(const TCHAR* InFunction);
	~FCallScope();

private:
	friend class ::FPythonLogCaptureIdleTest;
	FCallScope(const UFunction* InFunction, const TCHAR* InName);
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};

}

#endif
