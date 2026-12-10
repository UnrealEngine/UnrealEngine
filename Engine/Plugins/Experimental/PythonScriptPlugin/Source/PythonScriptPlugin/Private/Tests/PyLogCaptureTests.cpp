// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_PYTHON

#include "Misc/ScopeExit.h"
#include "PyGIL.h"
#include "PyLogCapture.h"
#include "PyPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonLogCaptureShutdownTest, "Python.LogCapture.Shutdown", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPythonLogCaptureShutdownTest::RunTest(const FString& Parameters)
{
	if (!Py_IsInitialized())
	{
		AddError(TEXT("Python must be enabled to exercise log capture shutdown"));
		return false;
	}

	FPyScopedGIL GIL;
	if (!TestFalse(TEXT("shutdown test starts without another open capture"), PyLogCapture::HasOpenSessions()))
	{
		return false;
	}

	FPyObjectPtr Globals = FPyObjectPtr::StealReference(PyDict_New());
	if (!Globals || PyDict_SetItemString(Globals.Get(), "__builtins__", PyEval_GetBuiltins()) != 0)
	{
		PyErr_Clear();
		AddError(TEXT("Could not create the test's Python namespace"));
		return false;
	}

	const auto Execute = [this, &Globals](const char* Script)
	{
		FPyObjectPtr Result = FPyObjectPtr::StealReference(PyRun_String(Script, Py_file_input, Globals.Get(), Globals.Get()));
		if (!Result)
		{
			PyErr_Print();
			AddError(TEXT("Log capture lifecycle assertion failed"));
			return false;
		}

		return true;
	};

	ON_SCOPE_EXIT
	{
		Execute(
			"if 'active' in globals() and active._active:\n"
			"    active.__exit__(None, None, None)\n");
		PyLogCapture::Initialize();
	};

	if (!Execute(
		"import unreal\n"
		"active = unreal.capture_logs(categories=['LogPython'], min_verbosity='Log')\n"
		"pending = unreal.capture_logs()\n"
		"active.__enter__()\n"
		"unreal.log('capture before shutdown')\n"
		"saved = active.messages\n"
		"assert [record.message for record in saved] == ['capture before shutdown']\n"))
	{
		return false;
	}

	PyLogCapture::Shutdown();
	if (!Execute(
		"for create in (unreal.capture_logs, type(pending), pending.__enter__):\n"
		"    try:\n"
		"        create()\n"
		"    except RuntimeError as error:\n"
		"        assert 'shutdown' in str(error)\n"
		"    else:\n"
		"        raise AssertionError('Capture reopened during shutdown')\n"
		"unreal.log('capture during shutdown')\n"
		"active.__exit__(None, None, None)\n"
		"assert active.messages == saved\n"))
	{
		return false;
	}

	PyLogCapture::Initialize();
	return Execute(
		"with unreal.capture_logs(categories=['LogPython'], min_verbosity='Log') as capture:\n"
		"    unreal.log('capture after reinitialization')\n"
		"assert [record.message for record in capture.messages] == ['capture after reinitialization']\n"
		"assert active.messages == saved\n");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPythonLogCaptureIdleTest, "Python.LogCapture.Idle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPythonLogCaptureIdleTest::RunTest(const FString& Parameters)
{
	if (!Py_IsInitialized())
	{
		AddError(TEXT("Python must be enabled to exercise idle capture behavior"));
		return false;
	}

	FPyScopedGIL GIL;
	if (!TestFalse(TEXT("idle test starts without another open capture"), PyLogCapture::HasOpenSessions()))
	{
		return false;
	}

	FPyObjectPtr Globals = FPyObjectPtr::StealReference(PyDict_New());
	if (!Globals || PyDict_SetItemString(Globals.Get(), "__builtins__", PyEval_GetBuiltins()) != 0)
	{
		PyErr_Clear();
		AddError(TEXT("Could not create the test's Python namespace"));
		return false;
	}

	const auto Execute = [this, &Globals](const char* Script)
	{
		FPyObjectPtr Result = FPyObjectPtr::StealReference(PyRun_String(Script, Py_file_input, Globals.Get(), Globals.Get()));
		if (!Result)
		{
			PyErr_Print();
			AddError(TEXT("Idle log capture assertion failed"));
			return false;
		}

		return true;
	};

	ON_SCOPE_EXIT
	{
		Execute("for name in ('inner', 'outer'):\n    capture = globals().get(name)\n    if capture is not None and capture._active:\n        capture.__exit__(None, None, None)\n");
	};

	const auto HasScope = []()
	{
		PyLogCapture::FCallScope Scope(TEXT("idle capture probe"));
		return static_cast<bool>(Scope.Impl);
	};

	if (!Execute("import unreal\nhandle = unreal.register_ticker_callback(lambda delta: False)\nunreal.unregister_ticker_callback(handle)\nouter = unreal.capture_logs()\n"))
	{
		return false;
	}

	TestFalse(TEXT("ticker registration and capture construction leave the per-call path off"), HasScope());
	if (!Execute("outer.__enter__()\ninner = unreal.capture_logs()\ninner.__enter__()\ninner.__exit__(None, None, None)\n"))
	{
		return false;
	}

	TestTrue(TEXT("closing an inner capture keeps the outer capture path enabled"), HasScope());
	if (!Execute("outer.__exit__(None, None, None)\n"))
	{
		return false;
	}

	TestFalse(TEXT("closing the last capture disables the per-call path"), HasScope());
	if (!Execute("import contextvars, gc\ncontext = contextvars.Context()\ncontext.run(lambda: unreal.capture_logs().__enter__())\ndel context\ngc.collect()\n"))
	{
		return false;
	}

	TestFalse(TEXT("collecting an abandoned capture disables the per-call path"), HasScope());
	return true;
}

#endif
