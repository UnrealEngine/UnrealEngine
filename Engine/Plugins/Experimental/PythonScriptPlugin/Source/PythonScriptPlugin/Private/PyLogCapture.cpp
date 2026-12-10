// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PyLogCapture.h"

#if WITH_PYTHON

#include "Async/InheritedContext.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Logging/LogVerbosity.h"
#include "Misc/Optional.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "PyConversion.h"
#include "PyPtr.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"

#include <atomic>

namespace PyLogCapture
{

namespace
{
constexpr int32 MaxMessages = 128;
constexpr int32 MaxMessageLength = 2048;
constexpr const char* SessionCapsuleName = "unreal.LogCaptureSession";
std::atomic<uint32> OpenSessionCount{0};

class FSession;
struct FSessionSnapshot;
PyObject* PythonizeSnapshot(const FSessionSnapshot& Snapshot);

class FCallIdentity
{
public:
	FCallIdentity(FString InFunction, FString InFilename, int32 InLine)
		: Function(MoveTemp(InFunction)), Filename(MoveTemp(InFilename)), Line(InLine)
	{
	}

private:
	friend PyObject* PythonizeSnapshot(const FSessionSnapshot& Snapshot);
	FString Function;
	FString Filename;
	int32 Line;
};

struct FMessage
{
	FName Category;
	FString Text;
	ELogVerbosity::Type Verbosity;
};

struct FRecord
{
	explicit FRecord(const TSharedRef<FCallIdentity, ESPMode::ThreadSafe>& InIdentity)
		: Identity(InIdentity)
	{
	}

	TSharedRef<FCallIdentity, ESPMode::ThreadSafe> Identity;
	TArray<FMessage> Messages;
};

struct FSessionSnapshot
{
	TArray<FRecord> Records;
	int32 DroppedMessages = 0;
};

class FSession
{
public:
	FSession(TSharedPtr<FSession, ESPMode::ThreadSafe> InParent, TOptional<TSet<FName>> InCategories, ELogVerbosity::Type InVerbosity)
		: Parent(MoveTemp(InParent))
		, Categories(MoveTemp(InCategories))
		, MaxVerbosity(InVerbosity)
	{
		OpenSessionCount.fetch_add(1, std::memory_order_relaxed);
	}

	~FSession()
	{
		Close();
	}

	void Close()
	{
		FScopeLock Lock(&Mutex);
		if (bOpen)
		{
			bOpen = false;
			OpenSessionCount.fetch_sub(1, std::memory_order_relaxed);
		}
	}

	void Append(const TSharedRef<FCallIdentity, ESPMode::ThreadSafe>& Identity, const TCHAR* Message, const FName& Category, ELogVerbosity::Type Verbosity)
	{
		{
			FScopeLock Lock(&Mutex);
			if (bOpen && MatchesFilters(Category, Verbosity))
			{
				if (MessageCount == MaxMessages)
				{
					++DroppedMessages;
				}
				else
				{
					FRecord* Record = Records.FindByPredicate([&Identity](const FRecord& Candidate)
					{
						return Candidate.Identity == Identity;
					});

					if (!Record)
					{
						Record = &Records.Emplace_GetRef(Identity);
					}

					int32 Length = 0;
					while (Length < MaxMessageLength && Message[Length] != 0)
					{
						++Length;
					}

					FString Text = FString::ConstructFromPtrSize(Message, Length);
					if (Message[Length] != 0)
					{
						Text += TEXT(" [truncated]");
					}

					Record->Messages.Add({Category, MoveTemp(Text), Verbosity});
					++MessageCount;
				}
			}
		}

		if (Parent)
		{
			Parent->Append(Identity, Message, Category, Verbosity);
		}
	}

	FSessionSnapshot Snapshot() const
	{
		FScopeLock Lock(&Mutex);
		return {Records, DroppedMessages};
	}

private:
	bool MatchesFilters(const FName& Category, ELogVerbosity::Type Verbosity) const
	{
		return Verbosity <= MaxVerbosity && (!Categories.IsSet() || Categories->Contains(Category));
	}

	mutable FCriticalSection Mutex;
	TArray<FRecord> Records;
	const TSharedPtr<FSession, ESPMode::ThreadSafe> Parent;
	const TOptional<TSet<FName>> Categories;
	const ELogVerbosity::Type MaxVerbosity;
	int32 MessageCount = 0;
	int32 DroppedMessages = 0;
	bool bOpen = true;
};

PyObject* PythonizeSnapshot(const FSessionSnapshot& Snapshot)
{
	FPyObjectPtr Calls = FPyObjectPtr::StealReference(PyList_New(0));
	if (!Calls)
	{
		return nullptr;
	}

	for (const FRecord& Record : Snapshot.Records)
	{
		FPyObjectPtr Entries = FPyObjectPtr::StealReference(PyList_New(0));
		if (!Entries)
		{
			return nullptr;
		}

		for (const FMessage& Message : Record.Messages)
		{
			FPyObjectPtr Entry = FPyObjectPtr::StealReference(Py_BuildValue("{s:s,s:s,s:s}",
				"severity", TCHAR_TO_UTF8(ToString(Message.Verbosity)),
				"category", TCHAR_TO_UTF8(*Message.Category.ToString()),
				"message", TCHAR_TO_UTF8(*Message.Text)));
			if (!Entry || PyList_Append(Entries.Get(), Entry.Get()) < 0)
			{
				return nullptr;
			}
		}

		const FCallIdentity& Identity = Record.Identity.Get();
		FPyObjectPtr Call = FPyObjectPtr::StealReference(Py_BuildValue("{s:s,s:s,s:i,s:O}",
			"function", TCHAR_TO_UTF8(*Identity.Function), "filename", TCHAR_TO_UTF8(*Identity.Filename),
			"line", Identity.Line, "messages", Entries.Get()));
		if (!Call || PyList_Append(Calls.Get(), Call.Get()) < 0)
		{
			return nullptr;
		}
	}

	return Py_BuildValue("(Oi)", Calls.Get(), Snapshot.DroppedMessages);
}

class FCall
{
public:
	FCall(
		TSharedRef<FSession, ESPMode::ThreadSafe> InSession,
		FString InFunction,
		FString InFilename,
		int32 InLine)
		: Session(MoveTemp(InSession))
		, Identity(MakeShared<FCallIdentity, ESPMode::ThreadSafe>(MoveTemp(InFunction), MoveTemp(InFilename), InLine))
	{
	}

	void Append(const TCHAR* Message, const FName& Category, ELogVerbosity::Type Verbosity) const
	{
		Session->Append(Identity, Message, Category, Verbosity);
	}

private:
	TSharedRef<FSession, ESPMode::ThreadSafe> Session;
	TSharedRef<FCallIdentity, ESPMode::ThreadSafe> Identity;
};

using FCallPtr = TSharedPtr<FCall, ESPMode::ThreadSafe>;
using FSessionPtr = TSharedPtr<FSession, ESPMode::ThreadSafe>;

thread_local FCallPtr Current;
FPyObjectPtr CaptureContext;

const UE::FInheritedContextExtension& GetExtension()
{
	static const UE::FInheritedContextExtension Extension = UE::MakeInheritedContextExtension([]() -> FCallPtr&
	{
		return Current;
	});
	return Extension;
}

class FLogSink : public FOutputDevice
{
public:
	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Verbosity < ELogVerbosity::Error || Verbosity > ELogVerbosity::VeryVerbose)
		{
			return;
		}

		const FCallPtr Call = Current;
		if (!Call)
		{
			return;
		}

		Call->Append(Message, Category, Verbosity);
	}

	virtual bool CanBeUsedOnAnyThread() const override
	{
		return true;
	}

	virtual bool CanBeUsedOnMultipleThreads() const override
	{
		return true;
	}
};

/** Owns the shared device from first capture until Python shutdown. Sessions retain their own
 * buffers; shutdown closes them and unregisters the device before its storage is destroyed. */
class FCaptureService
{
public:
	UE_NONCOPYABLE(FCaptureService);

	FCaptureService()
	{
		GLog->AddOutputDevice(&LogSink);
	}

	~FCaptureService()
	{
		for (const TWeakPtr<FSession, ESPMode::ThreadSafe>& WeakSession : Sessions)
		{
			if (const FSessionPtr Session = WeakSession.Pin())
			{
				Session->Close();
			}
		}

		GLog->RemoveOutputDevice(&LogSink);
	}

	void TrackSession(const FSessionPtr& Session)
	{
		Sessions.RemoveAll([](const TWeakPtr<FSession, ESPMode::ThreadSafe>& Candidate)
		{
			return !Candidate.IsValid();
		});
		Sessions.Add(Session);
	}

private:
	FLogSink LogSink;
	TArray<TWeakPtr<FSession, ESPMode::ThreadSafe>> Sessions;
};

TUniquePtr<FCaptureService> CaptureService;
bool bAvailable = false;

bool CheckAvailable()
{
	if (!bAvailable)
	{
		PyErr_SetString(PyExc_RuntimeError, "Log capture is unavailable during Python shutdown");
		return false;
	}

	return true;
}

FSessionPtr* GetSession(PyObject* Capsule)
{
	return static_cast<FSessionPtr*>(PyCapsule_GetPointer(Capsule, SessionCapsuleName));
}

void DestroySession(PyObject* Capsule)
{
	FSessionPtr* Session = GetSession(Capsule);
	if (Session)
	{
		(*Session)->Close();
		delete Session;
	}
}
}

struct FCallScope::FImpl
{
	FImpl()
		: Previous(Current), ExtensionScope(GetExtension())
	{
		Current.Reset();
	}

	~FImpl()
	{
		Current = MoveTemp(Previous);
	}

	FCallPtr Previous;
	UE::FInheritedContextExtensionScope ExtensionScope;
};

PyObject* GetContext(PyObject* InSelf, PyObject* InArgs)
{
	if (!CheckAvailable())
	{
		return nullptr;
	}

	if (!CaptureContext)
	{
		CaptureContext = FPyObjectPtr::StealReference(PyContextVar_New("unreal_log_capture", Py_None));
	}

	return CaptureContext ? Py_NewRef(CaptureContext.Get()) : nullptr;
}

PyObject* CreateCapture(PyObject* InSelf, PyObject* InArgs, PyObject* InKwds)
{
	if (!CheckAvailable())
	{
		return nullptr;
	}

	FPyObjectPtr Module = FPyObjectPtr::StealReference(PyImport_ImportModule("_log_capture"));
	FPyObjectPtr CaptureType = FPyObjectPtr::StealReference(Module ? PyObject_GetAttrString(Module.Get(), "LogsCapture") : nullptr);
	return CaptureType ? PyObject_Call(CaptureType.Get(), InArgs, InKwds) : nullptr;
}

PyObject* OpenSession(PyObject* InSelf, PyObject* InArgs)
{
	if (!CheckAvailable())
	{
		return nullptr;
	}

	PyObject* InParent = nullptr;
	PyObject* InCategories = nullptr;
	const char* InVerbosity = nullptr;
	if (!PyArg_ParseTuple(InArgs, "OOs:_open_log_capture_session", &InParent, &InCategories, &InVerbosity))
	{
		return nullptr;
	}

	TOptional<ELogVerbosity::Type> Verbosity;
	const FString VerbosityName(UTF8_TO_TCHAR(InVerbosity));
	for (int32 Level = ELogVerbosity::Error; Level <= ELogVerbosity::VeryVerbose; ++Level)
	{
		const ELogVerbosity::Type Candidate = static_cast<ELogVerbosity::Type>(Level);
		if (VerbosityName.Equals(ToString(Candidate), ESearchCase::IgnoreCase))
		{
			Verbosity = Candidate;
			break;
		}
	}

	if (!Verbosity.IsSet())
	{
		PyErr_SetString(PyExc_ValueError, "min_verbosity must be Error, Warning, Display, Log, Verbose or VeryVerbose");
		return nullptr;
	}

	TOptional<TSet<FName>> Categories;
	if (InCategories != Py_None)
	{
		FPyObjectPtr Sequence = FPyObjectPtr::StealReference(PySequence_Fast(InCategories, "categories must be an iterable of strings"));
		if (!Sequence)
		{
			return nullptr;
		}

		Categories.Emplace();
		for (Py_ssize_t Index = 0; Index < PySequence_Fast_GET_SIZE(Sequence.Get()); ++Index)
		{
			PyObject* CategoryObject = PySequence_Fast_GET_ITEM(Sequence.Get(), Index);
			if (!PyUnicode_Check(CategoryObject))
			{
				PyErr_SetString(PyExc_TypeError, "categories must contain only strings");
				return nullptr;
			}
			if (PyUnicode_FindChar(CategoryObject, 0, 0, PY_SSIZE_T_MAX, 1) >= 0)
			{
				PyErr_SetString(PyExc_ValueError, "category names must not contain null characters");
				return nullptr;
			}

			FString CategoryName;
			if (!PyConversion::Nativize(CategoryObject, CategoryName))
			{
				return nullptr;
			}

			if (CategoryName.Len() >= NAME_SIZE)
			{
				PyErr_Format(PyExc_ValueError, "category names must be shorter than %d characters", NAME_SIZE);
				return nullptr;
			}

			// Only a registered category can log, so an unknown name is skipped rather than interned.
			const FName Category(*CategoryName, FNAME_Find);
			if (!Category.IsNone())
			{
				Categories->Add(Category);
			}
		}
	}

	FSessionPtr Parent;
	if (InParent != Py_None)
	{
		FSessionPtr* ParentPtr = GetSession(InParent);
		if (!ParentPtr)
		{
			return nullptr;
		}

		Parent = *ParentPtr;
	}

	if (!CaptureService)
	{
		CaptureService = MakeUnique<FCaptureService>();
	}

	FSessionPtr Session = MakeShared<FSession, ESPMode::ThreadSafe>(MoveTemp(Parent), MoveTemp(Categories), Verbosity.GetValue());
	FSessionPtr* Handle = new FSessionPtr(Session);
	FPyObjectPtr Capsule = FPyObjectPtr::StealReference(PyCapsule_New(Handle, SessionCapsuleName, DestroySession));
	if (!Capsule)
	{
		delete Handle;
		return nullptr;
	}

	CaptureService->TrackSession(Session);
	return Capsule.Release();
}

PyObject* CloseSession(PyObject* InSelf, PyObject* InSession)
{
	FSessionPtr* Session = GetSession(InSession);
	if (!Session)
	{
		return nullptr;
	}

	(*Session)->Close();
	Py_RETURN_NONE;
}

PyObject* SnapshotSession(PyObject* InSelf, PyObject* InSession)
{
	FSessionPtr* Session = GetSession(InSession);
	return Session ? PythonizeSnapshot((*Session)->Snapshot()) : nullptr;
}

void Initialize()
{
	bAvailable = true;
}

bool HasOpenSessions()
{
	return OpenSessionCount.load(std::memory_order_relaxed) != 0;
}

void Shutdown()
{
	bAvailable = false;
	CaptureService.Reset();
	CaptureContext.Reset();
}

FCallScope::FCallScope(const UFunction* InFunction)
	: FCallScope(InFunction, nullptr)
{
}

FCallScope::FCallScope(const TCHAR* InFunction)
	: FCallScope(nullptr, InFunction)
{
}

FCallScope::~FCallScope() = default;

FCallScope::FCallScope(const UFunction* InFunction, const TCHAR* InName)
{
	if (!HasOpenSessions() || !CaptureContext)
	{
		return;
	}

	Impl = MakeUnique<FImpl>();
	PyObject* ErrorType = nullptr;
	PyObject* ErrorValue = nullptr;
	PyObject* ErrorTraceback = nullptr;
	PyErr_Fetch(&ErrorType, &ErrorValue, &ErrorTraceback);
	ON_SCOPE_EXIT
	{
		PyErr_Clear();
		PyErr_Restore(ErrorType, ErrorValue, ErrorTraceback);
	};

	PyObject* ActiveCapture = nullptr;
	if (PyContextVar_Get(CaptureContext.Get(), Py_None, &ActiveCapture) < 0)
	{
		return;
	}

	FPyObjectPtr Capture = FPyObjectPtr::StealReference(ActiveCapture);
	if (!Capture || Capture.Get() == Py_None)
	{
		return;
	}

	// A closed capture still gets a call: work that inherited it forwards to any open ancestor.
	FPyObjectPtr Capsule = FPyObjectPtr::StealReference(PyObject_GetAttrString(Capture.Get(), "_native"));
	FSessionPtr* Session = Capsule ? GetSession(Capsule.Get()) : nullptr;
	if (!Session)
	{
		return;
	}

	FString Filename;
	int32 Line = 0;
	if (PyFrameObject* Frame = PyEval_GetFrame())
	{
		Line = PyFrame_GetLineNumber(Frame);
		FPyObjectPtr Code = FPyObjectPtr::StealReference((PyObject*)PyFrame_GetCode(Frame));
		FPyObjectPtr File = FPyObjectPtr::StealReference(Code ? PyObject_GetAttrString(Code.Get(), "co_filename") : nullptr);
		if (File)
		{
			PyConversion::Nativize(File.Get(), Filename);
		}
	}

	Current = MakeShared<FCall, ESPMode::ThreadSafe>(
		Session->ToSharedRef(), InFunction ? InFunction->GetPathName() : FString(InName), MoveTemp(Filename), Line);
}

}

#endif
