// Copyright Epic Games, Inc. All Rights Reserved.

#include "PyWrapperInstancedStruct.h"

#include "PyConversion.h"
#include "PyGIL.h"
#include "PyPtr.h"
#include "PyUtil.h"
#include "PyWrapperTypeRegistry.h"
#include "PyWriteScope.h"
#include "StructUtils/InstancedStruct.h"

#if WITH_PYTHON

namespace UE::Python::InstancedStruct
{

namespace Private
{
	/**
	 * Sets Target from a Python value (a wrapped struct or None).
	 * @return false on failure, which sets a Python error unless the write scope that is open (if any) refused the value, which is for the caller to raise
	 */
	bool SetValue(FInstancedStruct& Target, PyObject* InPyValue, PyObject* InErrorContext)
	{
		if (InPyValue == Py_None)
		{
			Target.Reset();
			return true;
		}

		if (PyObject_TypeCheck(InPyValue, &PyWrapperStructType))
		{
			FPyWrapperStruct* PyStruct = (FPyWrapperStruct*)InPyValue;
			if (!FPyWrapperStruct::ValidateInternalState(PyStruct))
			{
				return false;
			}

			// The struct is copied as a whole, rather than converted one reference at a time
			if (!PyUtil::FWriteScope::PassesStructChecks(PyStruct->ScriptStruct, PyStruct->StructInstance))
			{
				return false;
			}

			if (IsInstancedStructType(PyStruct->ScriptStruct))
			{
				Target = *static_cast<const FInstancedStruct*>(PyStruct->StructInstance);
			}
			else
			{
				Target.InitializeAs(PyStruct->ScriptStruct, static_cast<const uint8*>(PyStruct->StructInstance));
			}
			return true;
		}

		PyUtil::SetPythonError(PyExc_TypeError, InErrorContext, *FString::Printf(TEXT("Cannot store '%s' in an InstancedStruct; expected an Unreal struct or None"), *PyUtil::GetFriendlyTypename(InPyValue)));
		return false;
	}

	FInstancedStruct* GetInstancedStruct(FPyWrapperStruct* InSelf)
	{
		if (!FPyWrapperStruct::ValidateInternalState(InSelf))
		{
			return nullptr;
		}
		return static_cast<FInstancedStruct*>(InSelf->StructInstance);
	}

	struct FMethods
	{
		static PyObject* GetValue(FPyWrapperStruct* InSelf)
		{
			FInstancedStruct* Instanced = GetInstancedStruct(InSelf);
			if (!Instanced)
			{
				return nullptr;
			}
			if (!Instanced->IsValid())
			{
				Py_RETURN_NONE;
			}

			UScriptStruct* ValueStruct = const_cast<UScriptStruct*>(Instanced->GetScriptStruct());
			return (PyObject*)FPyWrapperStructFactory::Get().CreateInstance(ValueStruct, Instanced->GetMutableMemory(), FPyWrapperOwnerContext(), EPyConversionMethod::Copy);
		}

		static PyObject* SetValue(FPyWrapperStruct* InSelf, PyObject* InArgs, PyObject* InKwds)
		{
			FInstancedStruct* Instanced = GetInstancedStruct(InSelf);
			if (!Instanced)
			{
				return nullptr;
			}

			PyObject* PyValue = nullptr;
			static const char* ArgsKwdList[] = { "value", nullptr };
			if (!PyArg_ParseTupleAndKeywords(InArgs, InKwds, "O:set_value", (char**)ArgsKwdList, &PyValue))
			{
				return nullptr;
			}

			// Setting the value overwrites the struct on its owner, if it has one, so is a write to the property that holds it
			PYUTIL_BEGIN_CONTAINER_WRITE(WriteScope, InSelf, PyUtil::FWriteScope::EContainerWrite::Store, nullptr)

			if (!Private::SetValue(*Instanced, PyValue, (PyObject*)InSelf))
			{
				WriteScope.RaiseIfDenied(InSelf);
				return nullptr;
			}
			Py_RETURN_NONE;
		}

		static PyObject* GetStructType(FPyWrapperStruct* InSelf)
		{
			FInstancedStruct* Instanced = GetInstancedStruct(InSelf);
			if (!Instanced)
			{
				return nullptr;
			}
			return PyConversion::Pythonize(const_cast<UScriptStruct*>(Instanced->GetScriptStruct()));
		}

		static PyObject* Reset(FPyWrapperStruct* InSelf, PyObject* InArgs, PyObject* InKwds)
		{
			FInstancedStruct* Instanced = GetInstancedStruct(InSelf);
			if (!Instanced)
			{
				return nullptr;
			}

			PyObject* PyStructType = nullptr;
			static const char* ArgsKwdList[] = { "struct_type", nullptr };
			if (!PyArg_ParseTupleAndKeywords(InArgs, InKwds, "|O:reset", (char**)ArgsKwdList, &PyStructType))
			{
				return nullptr;
			}

			const UScriptStruct* NewStructType = nullptr;
			if (PyStructType && PyStructType != Py_None)
			{
				if (PyType_Check(PyStructType) && PyType_IsSubtype((PyTypeObject*)PyStructType, &PyWrapperStructType))
				{
					NewStructType = FPyWrapperStructMetaData::GetStruct((PyTypeObject*)PyStructType);
				}
				else
				{
					UObject* StructObject = nullptr;
					if (PyConversion::Nativize(PyStructType, StructObject, PyConversion::ESetErrorState::No))
					{
						NewStructType = Cast<UScriptStruct>(StructObject);
					}
				}

				if (!NewStructType)
				{
					PyUtil::SetPythonError(PyExc_TypeError, InSelf, *FString::Printf(TEXT("Cannot reset an InstancedStruct to '%s'; expected a ScriptStruct or an Unreal struct type"), *PyUtil::GetFriendlyTypename(PyStructType)));
					return nullptr;
				}
			}

			// Resetting overwrites the struct on its owner, if it has one, so is a write to the property that holds it, though it stores nothing from script
			PYUTIL_BEGIN_CONTAINER_WRITE(WriteScope, InSelf, PyUtil::FWriteScope::EContainerWrite::Modify, nullptr)

			Instanced->InitializeAs(NewStructType);
			Py_RETURN_NONE;
		}

		static PyObject* IsValid(FPyWrapperStruct* InSelf)
		{
			FInstancedStruct* Instanced = GetInstancedStruct(InSelf);
			if (!Instanced)
			{
				return nullptr;
			}
			return PyConversion::Pythonize(Instanced->IsValid());
		}
	};
}

bool IsInstancedStructType(const UScriptStruct* InStruct)
{
	return InStruct == FInstancedStruct::StaticStruct();
}

FPyWrapperStruct* WrapValue(PyObject* InPyValue, PyTypeObject* InType)
{
	if (InPyValue != Py_None && !PyObject_TypeCheck(InPyValue, &PyWrapperStructType))
	{
		return nullptr;
	}

	FPyWrapperStructPtr NewStruct = FPyWrapperStructPtr::StealReference(FPyWrapperStruct::New(InType));
	if (!NewStruct || FPyWrapperStruct::Init(NewStruct) != 0)
	{
		return nullptr;
	}

	FInstancedStruct* Instanced = Private::GetInstancedStruct(NewStruct);
	if (!Instanced || !Private::SetValue(*Instanced, InPyValue, (PyObject*)NewStruct.Get()))
	{
		return nullptr;
	}
	return NewStruct.Release();
}

int Init(FPyWrapperStruct* InSelf, PyObject* InArgs, PyObject* InKwds)
{
	PyObject* PyValue = nullptr;
	static const char* ArgsKwdList[] = { "value", nullptr };
	if (!PyArg_ParseTupleAndKeywords(InArgs, InKwds, "|O:call", (char**)ArgsKwdList, &PyValue))
	{
		return -1;
	}

	FInstancedStruct* Instanced = Private::GetInstancedStruct(InSelf);
	if (!Instanced)
	{
		return -1;
	}
	if (PyValue && !Private::SetValue(*Instanced, PyValue, (PyObject*)InSelf))
	{
		return -1;
	}
	return 0;
}

void AddMethods(PyTypeObject* InPyType)
{
	// NOTE: _T = typing.TypeVar('_T') and Type/Any/Union/Optional are defined by the Python typing module.
	static PyMethodDef PyMethods[] = {
		{ "get_value", PyCFunctionCast(&Private::FMethods::GetValue), METH_NOARGS, "get_value(self) -> Optional[StructBase] -- get a copy of the struct held by this instanced struct (as its most specific wrapped type), or None if it is empty" },
		{ "set_value", PyCFunctionCast(&Private::FMethods::SetValue), METH_VARARGS | METH_KEYWORDS, "set_value(self, value: Optional[StructBase]) -> None -- store a copy of the given struct (of any type) in this instanced struct, or empty it if value is None" },
		{ "get_struct_type", PyCFunctionCast(&Private::FMethods::GetStructType), METH_NOARGS, "get_struct_type(self) -> Optional[ScriptStruct] -- get the type of the struct held by this instanced struct, or None if it is empty" },
		{ "reset", PyCFunctionCast(&Private::FMethods::Reset), METH_VARARGS | METH_KEYWORDS, "reset(self, struct_type: Optional[Union[ScriptStruct, Type[StructBase]]] = None) -> None -- empty this instanced struct, or reset it to a default-constructed struct of the given type" },
		{ "is_valid", PyCFunctionCast(&Private::FMethods::IsValid), METH_NOARGS, "is_valid(self) -> bool -- True if this instanced struct holds a struct" },
		{ nullptr, nullptr, 0, nullptr }
	};

	FPyScopedGIL GIL;
	for (PyMethodDef* MethodDef = PyMethods; MethodDef->ml_name; ++MethodDef)
	{
		FPyObjectPtr MethodDescriptor = FPyObjectPtr::StealReference(PyDescr_NewMethod(InPyType, MethodDef));
		if (MethodDescriptor)
		{
			PyDict_SetItemString(InPyType->tp_dict, MethodDef->ml_name, MethodDescriptor);
		}
	}
	PyType_Modified(InPyType);
}

}

#endif	// WITH_PYTHON
