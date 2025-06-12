// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"
#include "Containers/AnsiString.h"
#include "Containers/Utf8String.h"
#include "Containers/StringView.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Misc/TVariant.h"
#include "Templates/RefCounting.h"


#include <type_traits>

template<typename>
struct deferred_false : std::false_type {};


template<typename T>
class TErrorStructFeatures
{
public:
	static const FAnsiStringView GetErrorDetailsLogEntryNameAsString()
	{
		static_assert(deferred_false<T>::value, "All types are required to define DECLARE_ERRORSTRUCT_FEATURES to be used as a error context type");
		return ANSITEXTVIEW("");
	}
	static const FAnsiStringView GetErrorDetailsTypeNameAsString()
	{
		static_assert(deferred_false<T>::value, "All types are required to define DECLARE_ERRORSTRUCT_FEATURES to be used as a error context type");
		return ANSITEXTVIEW("");
	}

	static const FAnsiStringView GetErrorContextTypeNameAsString()
	{
		static_assert(deferred_false<T>::value, "All types are required to define DECLARE_ERRORSTRUCT_FEATURES to be used as a error context type");
		return ANSITEXTVIEW("");
	}
};



#define DECLARE_ERRORSTRUCT_FEATURES(DetailsNameSpace, DetailsStructName)\
	template<>\
	class TErrorStructFeatures<UE::UnifiedError::DetailsNameSpace::DetailsStructName>\
	{\
	public:\
		static const FAnsiStringView GetErrorDetailsLogEntryNameAsString() \
		{\
			return ANSITEXTVIEW(#DetailsNameSpace"_"#DetailsStructName);\
		}\
		static const FAnsiStringView GetErrorDetailsTypeNameAsString() \
		{\
			return ANSITEXTVIEW("TErrorDetails<"#DetailsNameSpace"::"#DetailsStructName">");\
		}\
		static const FAnsiStringView GetErrorContextTypeNameAsString() \
		{\
			return ANSITEXTVIEW(#DetailsNameSpace"::"#DetailsStructName);\
		}\
	};



template <unsigned int N>
struct TStringLiteralWithColonsReplaced
{
	constexpr TStringLiteralWithColonsReplaced(const char(&InStr)[N])
	{
		int outIndex = 0;
		int i = 0;
		for (; i < N; ++i)
		{
			if (InStr[i] == '\0')
			{
				Str[outIndex] = InStr[i];
				break;
			}
			else if (InStr[i] == ':' && InStr[i + 1] == ':')
			{
				Str[outIndex] = '_';
				++outIndex;
			}
			else if (InStr[i] != ':')
			{
				Str[outIndex] = InStr[i];
				++outIndex;
			}
		}
		for (; outIndex < N; ++outIndex)
		{
			Str[outIndex] = '\0';
		}
	}

	char Str[N];
};

constexpr uint64 CompileTimeHashString(const char* String)
{
	// Based on djb2
	uint64 Result = 5381;
	while (char Ch = *String++)
	{
		Result = ((Result << 5) + Result) + Ch;
	}
	return Result;
}

// TODO Daniel: StaticDetailsTypeId is intended to register the creation functions with the FErrorDetailsRegistry for support of serialization / deserialization of error details

#define DECLARE_ERROR_DETAILS_INTERNAL(DetailsNamespace, TypeName)\
	inline static constexpr FAnsiStringView StaticGetErrorDetailsTypeName() \
	{\
		return #DetailsNamespace"::"#TypeName;\
	}\
	virtual const FAnsiStringView GetErrorDetailsTypeName() const override \
	{\
		return StaticGetErrorDetailsTypeName();\
	}\
	inline static FAnsiStringView StaticGetErrorDetailsTypeNameForLog() \
	{\
		static auto Replaced = TStringLiteralWithColonsReplaced(#DetailsNamespace"_"#TypeName);\
		return Replaced.Str;\
	}\
	virtual const FAnsiStringView GetErrorDetailsTypeNameForLog() const override\
	{\
		return StaticGetErrorDetailsTypeNameForLog(); \
	}\
	virtual uint64 GetErrorDetailsTypeId() const \
	{ \
		return StaticGetErrorDetailsTypeId(); \
	}\
	static uint64 StaticGetErrorDetailsTypeId() \
	{ \
		return CompileTimeHashString(StaticGetErrorDetailsTypeName().GetData()); \
	}


#define DECLARE_FERROR_DETAILS_ABSTRACT(DetailsNamespace, TypeName)\
	public:\
	DECLARE_ERROR_DETAILS_INTERNAL(DetailsNamespace, TypeName);
	
	// inline const uint32 StaticDetailsTypeId = UE::UnifiedError::FErrorDetailsRegistry::Get().RegisterDetails(StaticGetErrorDetailsTypeName(), nullptr);
	
	

#define DECLARE_FERROR_DETAILS(DetailsNamespace, TypeName)\
	public:\
	DECLARE_ERROR_DETAILS_INTERNAL(DetailsNamespace, TypeName);\
	friend IErrorDetails* Create();\
	inline static IErrorDetails* Create()\
	{\
		return new TypeName();\
	}

	// inline const uint32 StaticDetailsTypeId = UE::UnifiedError::FErrorDetailsRegistry::Get().RegisterDetails(StaticGetErrorDetailsTypeName(), TFunction<IErrorDetails* ()>([]() -> IErrorDetails* { return TypeName::Create(); }));
	



namespace UE::UnifiedError
{
	
	namespace DetailsTypes
	{
		inline constexpr int32 IERROR_DETAILS_TYPE = 1;
		inline constexpr int32 STATIC_ERROR_DETAILS_TYPE = 2;
		inline constexpr int32 DYNAMIC_ERROR_DETAILS_TYPE = 3;
		inline constexpr int32 FIRST_CUSTOM_DETAILS_TYPE = 4;
	}

	/// <summary>
	/// IErrorPropertyExtractor is an interface used to visit properties exposed by IErrorDetails implementations
	/// See also IErrorDetails::GetErrorDetails
	/// </summary>
	class IErrorPropertyExtractor
	{
	public:
		virtual void AddProperty(const FUtf8StringView& PropertyName, const FStringView& PropertyValue) = 0;
		virtual void AddProperty(const FUtf8StringView& PropertyName, const FUtf8StringView& PropertyValue) = 0;
		virtual void AddProperty(const FUtf8StringView& PropertyName, const FText& PropertyValue) = 0;
		virtual void AddProperty(const FUtf8StringView& PropertyName, const int64 PropertyValue) = 0;
		virtual void AddProperty(const FUtf8StringView& PropertyName, const int32 PropertyValue) = 0;
		virtual void AddProperty(const FUtf8StringView& PropertyName, const float PropertyValue) = 0;
		virtual void AddProperty(const FUtf8StringView& PropertyName, const double PropertyValue) = 0;
	};

	class FError;

	// helper class to make pass by string view effiecent while also allowing pass by other strings
	/*class FAnyString
	{
	private:
		TVariant<FUtf8String, FUtf8StringView> VariantString;
	public:
		
		void ReferenceString(FUtf8StringView InStringView)
		{
			VariantString.Set<FUtf8StringView>(InStringView);
		}
		void CopyString(FUtf8StringView InString)
		{
			VariantString.Set<FUtf8String>(FUtf8String(InString));
		}

		FUtf8StringView GetUtf8StringView() const
		{
			if (VariantString.IsType<FUtf8StringView>())
			{
				return VariantString.Get<FUtf8StringView>();
			}
			else if (VariantString.IsType<FUtf8String>())
			{
				return VariantString.Get<FUtf8String>();
			}
			return FUtf8StringView();
		}
	};*/

	class IErrorDetails : public IRefCountedObject
	{
	public:
		virtual ~IErrorDetails() = default;

		/// <summary>
		/// GetErrorFormatString; specifies the default error format string to be used when generating FError::GetErrorMessage.
		///	 The format string can specify any property exposed by any encapsulated IErrorDetails::GetErrorProperties.
		///  Example: GetErrorProperties adds Name:"ModuleId" Value:10. GetErrorFormatString returns "Module id was {ModuleId}".  Result "Module id was 10".
		/// </summary>
		/// <param name="Error"></param>
		/// <returns></returns>
		virtual const FText GetErrorFormatString(const FError& Error) const = 0;

		/// <summary>
		/// GetErrorProperties; used to expose error properties in name:value format, Error properties can be used for string formating functions, searching, exposing context to higher level stacks
		///	 See also: FError::GetErrorMessage, IErrorDetails::GetErrorFormatString, FError::GetDetailByKey
		/// </summary>
		/// <param name="Error"></param>
		/// <param name="OutProperties"></param>
		CORE_API virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const = 0;

		/// <summary>
		/// GetInnerErrorDetails; Exposes inner error details to FError, if this ErrorDetails allows inner details
		/// </summary>
		/// <returns></returns>
		virtual TRefCountPtr<const IErrorDetails> GetInnerErrorDetails() const { return nullptr; }

		/// <summary>
		/// SetInnerErrorDetails; Exposes inner error details to FError, if this ErrorDetails allows inner details
		/// </summary>
		/// <returns></returns>
		virtual void SetInnerErrorDetails(TRefCountPtr<const IErrorDetails> ErrorDetails) { checkf(false, TEXT("SetInnerErrorDetails not implemented!")); }

		/// <summary>
		/// GetErrorDetialsTypeId; Simple type information for error details, generated using hash of details name
		///  See also: #define FERROR_DETAILS
		/// </summary>
		/// <returns></returns>
		virtual uint64 GetErrorDetailsTypeId() const = 0;

		/*

		virtual FAnyString GetErrorCodeString(const FError& Error) const = 0;
		virtual FAnyString GetModuleIdString(const FError& Error) const = 0;
*/

		CORE_API virtual const FAnsiStringView GetErrorDetailsTypeName() const = 0;
		CORE_API virtual const FAnsiStringView GetErrorDetailsTypeNameForLog() const = 0;
		virtual void SerializeToCb(FCbWriter& Writer, const FError& Error) const =0;


		virtual bool ShouldIncludeInContextMessage() const { return true; }
	};


	/// <summary>
	/// FManditoryErrorDetails 
	/// every FError needs to be initialized with one of these, it contains core information about the error including errorcodestring and module name
	/// </summary>
	class FManditoryErrorDetails : public IErrorDetails
	{
		DECLARE_FERROR_DETAILS_ABSTRACT(UnifiedError, FManditoryErrorDetails);
	private:
	public:
		virtual FAnsiString GetErrorCodeString(const FError& Error) const = 0;
		virtual FAnsiString GetModuleIdString(const FError& Error) const = 0;
	};

	class FErrorDetailsRegistry
	{
	private:
		TMap<uint32, TFunction<IErrorDetails* ()>> CreateFunctions;

		FErrorDetailsRegistry() { }
	public:
		static FErrorDetailsRegistry& Get()
		{
			static FErrorDetailsRegistry Registry;
			return Registry;
		}

		CORE_API uint32 RegisterDetails(const FAnsiStringView& ErrorDetailsName, TFunction<IErrorDetails*()> CreationFunction);
	};


	/// <summary>
	/// FRefCountedErrorDetails; base implementation of refcounting for IErrorDetails, this is used for heap allocated IErrorDetails implementations
	/// </summary>
	class FRefCountedErrorDetails : public IErrorDetails, public FRefCountBase
	{
		DECLARE_FERROR_DETAILS_ABSTRACT(UnifiedError, FRefCountedErrorDetails);


		CORE_API virtual ~FRefCountedErrorDetails();

		virtual FReturnedRefCountValue AddRef() const final { return FRefCountBase::AddRef(); }
		virtual uint32 Release() const final { return FRefCountBase::Release(); }
		virtual uint32 GetRefCount() const final { return FRefCountBase::GetRefCount(); }

		/*using FRefCountBase::AddRef;
		using FRefCountBase::Release;
		using FRefCountBase::GetRefCount;*/
	};


	/// <summary>
	/// FDynamicErrorDetails; base implementation of inner error details, for use by derived classes to reduce unnessisary reimplementation 
	/// </summary>
	class FDynamicErrorDetails : public FRefCountedErrorDetails
	{
		DECLARE_FERROR_DETAILS_ABSTRACT(UnifiedError, FDynamicErrorDetails);
	private:
		TRefCountPtr<const IErrorDetails> InnerErrorDetails;
	public:
		CORE_API FDynamicErrorDetails(TRefCountPtr<const IErrorDetails> InInnerErrorDetails = nullptr);
		CORE_API virtual ~FDynamicErrorDetails();


		// IErrorDetails functions
		CORE_API virtual void SetInnerErrorDetails(TRefCountPtr<const IErrorDetails> InInnerErrorDetails);
		virtual TRefCountPtr<const IErrorDetails> GetInnerErrorDetails() const { return InnerErrorDetails; }

/*
		virtual FAnyString GetErrorCodeString(const FError& Error) const override;
		virtual FAnyString GetModuleIdString(const FError& Error) const override;
*/


		/// <summary>
		/// GetErrorFormatString; Pass through to the InnerErrorDetails.
		/// </summary>
		/// <param name="Error"></param>
		/// <returns></returns>
		CORE_API virtual const FText GetErrorFormatString(const FError& Error) const override;

		/// <summary>
		/// GetErrorProperties; by default pass through to the InnerErrorDetails.
		///  It's expected FDynamicErrorDetails will be derived from and implement GetErrorProperties.  Declared in header to avoid issues with dll exports
		/// </summary>
		/// <param name="Error"></param>
		/// <param name="OutProperties"></param>
		virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const override
	{
			InnerErrorDetails->GetErrorProperties(Error, OutProperties);
		}
	};


	class FError;
} // UE::UnifiedError

template <typename ValueType>
inline void GatherPropertiesForError(const UE::UnifiedError::FError& Writer, const ValueType& Value, UE::UnifiedError::IErrorPropertyExtractor& Extractor)
{
	static_assert(deferred_false<ValueType>::value, "undefined function, define your own function pls");
}

namespace UE::UnifiedError
{

	template<typename T>
	class TErrorDetails : public FDynamicErrorDetails
	{
	public:
		TErrorDetails() {}
		TErrorDetails(T&& InErrorDetail, bool bInAppendContextToMessage)
		{
			ErrorDetail = MoveTemp(InErrorDetail);
			bAppendContextToMessage = bInAppendContextToMessage;
		}
		/*TErrorDetails(T&& InErrorDetail, TRefCountPtr<const IErrorDetails> InInnerErrorDetails) : FDynamicErrorDetails(InInnerErrorDetails)
		{
			ErrorDetail = MoveTemp(InErrorDetail);
		}*/

		friend IErrorDetails* Create();
		inline static IErrorDetails* Create()
		{
			return new TErrorDetails<T>();
		}

		static uint64 StaticGetErrorDetailsTypeId()
		{
			return CompileTimeHashString(TErrorStructFeatures<T>::GetErrorDetailsTypeNameAsString().GetData());
		}
		virtual uint64 GetErrorDetailsTypeId() const
		{
			return StaticGetErrorDetailsTypeId();
		}

		/*inline static const uint32 StaticDetailsTypeId = UE::UnifiedError::FErrorDetailsRegistry::Get().RegisterDetails(TErrorStructFeatures<T>::GetErrorDetailsTypeNameAsString(), TFunction<IErrorDetails * ()>([]() -> IErrorDetails* { return Create(); }));
		static uint32 StaticGetErrorDetailsTypeId()
		{
			return StaticDetailsTypeId;
		}
		virtual uint32 GetErrorDetailsTypeId() const
		{
			return StaticGetErrorDetailsTypeId();
		}*/


		static FAnsiStringView StaticGetErrorDetailsTypeName()
		{
			return TErrorStructFeatures<T>::GetErrorDetailsTypeNameAsString();
		}
		const FAnsiStringView GetErrorDetailsTypeName() const override
		{
			return TErrorStructFeatures<T>::GetErrorDetailsTypeNameAsString();
		}

		const FAnsiStringView GetErrorDetailsTypeNameForLog() const override
		{
			return TErrorStructFeatures<T>::GetErrorDetailsLogEntryNameAsString();
		}

	private:
		T ErrorDetail;
		bool bAppendContextToMessage = false;

	public:
		const T& GetErrorContext() const
		{
			return ErrorDetail;
		}

		virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const override
		{
			GatherPropertiesForError(Error, ErrorDetail, OutProperties);
			
			FDynamicErrorDetails::GetErrorProperties(Error, OutProperties);
		}
		virtual void SerializeToCb(FCbWriter& Writer, const FError& Error) const override
		{
			SerializeForLog(Writer, ErrorDetail);
		}

		virtual const FText GetErrorFormatString(const FError& Error) const override
		{
			if (bAppendContextToMessage)
			{
				return FText::Join(FText::FromString(" "), FDynamicErrorDetails::GetErrorFormatString(Error), FText::FromString(FUtf8String::Printf("{%s}", GetErrorDetailsTypeNameForLog().GetData())));
			}
			return FDynamicErrorDetails::GetErrorFormatString(Error);
		}

		const T& GetValue() const
		{
			return ErrorDetail;
		}

	};

	class FError
	{
	private: 
		int32 ErrorCode;
		int32 ModuleId;
		TRefCountPtr<const IErrorDetails> ErrorDetails;
	public:
		FError(int32 InModuleId, int32 InErrorCode, const FManditoryErrorDetails* InErrorDetails)
		{
			ErrorCode = InErrorCode;
			ModuleId = InModuleId;
			ErrorDetails = InErrorDetails;
		}
	public:
		FError(FError&& InError)
		{
			ErrorCode = InError.ErrorCode;
			InError.ErrorCode = 0;
			ModuleId = InError.ModuleId;
			InError.ModuleId = 0;
			if (InError.ErrorDetails)
			{
				ErrorDetails = InError.ErrorDetails;
				InError.ErrorDetails = nullptr;
			}
		}

		FError(const FError& InError)
		{
			ErrorCode = InError.ErrorCode;
			ModuleId = InError.ModuleId;
			ErrorDetails = InError.ErrorDetails;
		}

		~FError()
		{
			Invalidate();
		}

		void GetErrorProperties(IErrorPropertyExtractor& Visitor) const;

		CORE_API int32 GetErrorCode() const;
		CORE_API int32 GetModuleId() const;

		CORE_API FText GetErrorMessage(bool bAppendContext = false) const;
		CORE_API FText GetFormatErrorText() const;

		template<typename T>
		void PushErrorContext(T&& InErrorStruct, bool bShouldAppendToErrorMessage = false)
		{
			PushErrorDetails(TRefCountPtr<IErrorDetails>(new TErrorDetails<T>(MoveTemp(InErrorStruct), bShouldAppendToErrorMessage)));
		}

		template<typename T>
		const T* GetErrorContext() const
		{

			TRefCountPtr<const TErrorDetails<T>> CurrentDetails = GetErrorDetails<const TErrorDetails<T>>();
			if (const TErrorDetails<T>* Details = CurrentDetails.GetReference())
			{
				return &Details->GetErrorContext();
			}
			return nullptr;

			/*TRefCountPtr<const IErrorDetails> CurrentIt = ErrorDetails;
			while (CurrentIt != nullptr)
			{
				if (CurrentIt->GetErrorDetailsTypeId() == GetErrorDetails<>)
				{
					const TErrorDetails<const T>* Details = (const TErrorDetails<const T>*)(CurrentIt.GetReference());
					return &Details->GetErrorContext();
				}
				CurrentIt = CurrentIt->GetInnerErrorDetails();
			}
			return nullptr;*/
		}

		CORE_API FAnsiString GetErrorCodeString() const;
		CORE_API FAnsiString GetModuleIdString() const;


		/// <summary>
		/// GetFullErrorCodeString, Return the combined module id and error code
		/// </summary>
		/// <returns></returns>
		CORE_API FAnsiString GetModuleIdAndErrorCodeString() const;

		CORE_API void AppendFormatString(FText&& InFormatString);

		CORE_API void SerializeDetailsForLog(FCbWriter& Writer) const;

		CORE_API bool GetDetailByKey(const FUtf8StringView& KeyName, FString& Result) const;
		CORE_API bool GetDetailByKey(const FUtf8StringView& KeyName, FUtf8String& Result) const;
		CORE_API bool GetDetailByKey(const FUtf8StringView& KeyName, FText& Result) const;
		CORE_API bool GetDetailByKey(const FUtf8StringView& KeyName, int64& Result) const;
		CORE_API bool GetDetailByKey(const FUtf8StringView& KeyName, int32& Result) const;
		CORE_API bool GetDetailByKey(const FUtf8StringView& KeyName, double& Result) const;
		CORE_API bool GetDetailByKey(const FUtf8StringView& KeyName, float& Result) const;

		FORCEINLINE bool IsValid() const
		{
			return (ErrorCode != 0) && (ModuleId != 0);
		}

		inline void Invalidate()
		{
			ErrorCode = 0;
			ModuleId = 0;
			ErrorDetails = nullptr;
		}
	private:

		const FManditoryErrorDetails* GetManditoryErrorDetails() const;

		CORE_API void PushErrorDetails(TRefCountPtr<IErrorDetails> InErrorDetails);
		template<typename DetailType>
		TRefCountPtr<const DetailType> GetErrorDetails() const
		{
			TRefCountPtr<const IErrorDetails> CurrentIt = ErrorDetails;
			while (CurrentIt != nullptr)
			{
				if (CurrentIt->GetErrorDetailsTypeId() == DetailType::StaticGetErrorDetailsTypeId())
				{
					return TRefCountPtr<const DetailType>((const DetailType*)CurrentIt.GetReference());
				}
				CurrentIt = CurrentIt->GetInnerErrorDetails();
			}
			return nullptr;
		}

		friend bool operator==(const FError& Error, const FError& OtherError)
		{
			if ((Error.ModuleId == OtherError.ModuleId) &&
				(Error.ErrorCode == OtherError.ErrorCode))
			{
				return true;
			}
			return false;
		}

		TRefCountPtr<const IErrorDetails> GetInnerMostErrorDetails() const;
	};


	class FErrorRegistry
	{
	public:
		static FErrorRegistry& Get()
		{
			static FErrorRegistry StaticRegistry;
			return StaticRegistry;
		}


	private:

		FErrorRegistry() {}

	public:
		inline uint32 RegisterModule(const FStringView& ModuleName)
		{
			// todo: need to replace this with a stable hashing function
			uint32 ModuleId = GetTypeHash(ModuleName);
			checkf(ModuleNameMap.Contains(ModuleId) == false, TEXT("Module %s and %s are trying to register under module id %d"), ModuleName.GetData(), *ModuleNameMap.FindRef(ModuleId), ModuleId);
			ModuleNameMap.Add(ModuleId, ModuleName.GetData());
			return ModuleId;
		}

		inline int32 RegisterErrorCode(const FStringView& ErrorName, int32 ModuleId, int32 ErrorCode)
		{
			TPair<int32, int32> CombinedErrorId(ModuleId, ErrorCode);
			checkf(ErrorCodeNameMap.Contains(CombinedErrorId) == false, TEXT("Error %s and %s are trying to register under same error code moduleid:%d errorcode:%d"), ErrorName.GetData(), *ErrorCodeNameMap.FindRef(CombinedErrorId), ModuleId, ErrorCode);
			ErrorCodeNameMap.Add(CombinedErrorId, ErrorName.GetData());
			return ErrorCode;
		}

	private:
		TMap<int32, FString> ModuleNameMap;
		TMap<TPair<int32, int32>, FString> ErrorCodeNameMap;
	};



	/// <summary>
	/// FStaticErrorDetails; static error details and members are statically allocated
	///  Every error which uses DEFINE_ERROR will have FStaticErrorDetails generated for it
	///  Can not rely on it to be available for every error as some Error conversion functions will not use pregenerated errors or error codesF
	///  Use FError::GetErrorDetails to discover FStaticErrorDetails
	/// </summary>
	class FStaticErrorDetails : public FManditoryErrorDetails
	{
		DECLARE_FERROR_DETAILS_ABSTRACT(UnifiedError, FStaticErrorDetails);
	private:
		const FAnsiStringView& ErrorName;
		const FAnsiStringView& ModuleName;
		FText ErrorFormatString;
	public:
		// TODO: convert AnsiStringView to UTF8StringView when c++ 20 is supported
		CORE_API FStaticErrorDetails(const FAnsiStringView& InErrorName, const FAnsiStringView& InModuleName, const FText& InErrorFormatString);

		virtual ~FStaticErrorDetails() = default;

		/// <summary>
		/// GetErrorCodeString; Accessor for ErrorName.  
		///  Can be called directly on FStaticErrorDetails object.  
		///  See also: FError::GetErrorDetails
		/// </summary>
		/// <returns></returns>
		virtual FAnsiString GetErrorCodeString(const FError& Error) const override
		{
			return FAnsiString(ErrorName);
		}


		/// <summary>
		/// GetModuleIdString; accessor for ModuleName.
		///  Can be called directly on FStaticErrorDetails object
		///  See also: FError::GetErrorDetails
		/// </summary>
		virtual FAnsiString GetModuleIdString(const FError& Error) const override
		{
			return FAnsiString(ModuleName);
		}

		// IErrorDetails implementation

		/// <summary>
		/// GetErrorProperties;  Adds error properties exposed by this error details object to the OutProperties value
		///  FStaticErrorDetails includes error details all errors have ErrorCode, ModuleId, ErrorCodeString, ModuleIdString
		///  These can be used in any error format string see also GetErrorFormatString
		/// </summary>
		/// <param name="Error"></param>
		/// <param name="OutProperties"></param>
		virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const
		{
			OutProperties.AddProperty(UTF8TEXTVIEW("ErrorCodeString"), ErrorName);
			OutProperties.AddProperty(UTF8TEXTVIEW("ModuleIdString"), ModuleName);
			OutProperties.AddProperty(UTF8TEXTVIEW("ErrorCode"), Error.GetErrorCode());
			OutProperties.AddProperty(UTF8TEXTVIEW("ModuleId"), Error.GetModuleId());
		}

		/// <summary>
		/// GetErrorFormatString; return the localized format text generated in DECLARE_ERROR macro.
		/// </summary>
		/// <param name="Error"></param>
		/// <returns></returns>
		CORE_API virtual const FText GetErrorFormatString(const FError& Error) const final;

		virtual void SerializeToCb(FCbWriter& Writer, const FError& Error) const final
		{
			Writer.BeginObject();
			Writer.AddString(UTF8TEXTVIEW("$format"), UTF8TEXTVIEW("({ModuleIdString}.{ErrorCodeString})"));
			Writer.AddString(UTF8TEXTVIEW("$type"), UTF8TEXTVIEW("FStaticErrorDetails"));
			Writer.AddString(UTF8TEXTVIEW("ErrorCodeString"), ErrorName);
			Writer.AddString(UTF8TEXTVIEW("ModuleIdString"), ModuleName);
			Writer.AddInteger(UTF8TEXTVIEW("ErrorCode"), Error.GetErrorCode());
			Writer.AddInteger(UTF8TEXTVIEW("ModuleId"), Error.GetModuleId());
			Writer.EndObject();
		}

		// IRefCountedObject implementation
		//  FStaticErrorDetails is statically allocated, make sure it is never released.
		virtual FReturnedRefCountValue AddRef() const final { return FReturnedRefCountValue(10); }
		virtual uint32 Release() const final { return 10; }
		virtual uint32 GetRefCount() const final { return 10; }

		virtual bool ShouldIncludeInContextMessage() const { return false; }
	};

	class FTextFormatArgsPropertyExtractor : public IErrorPropertyExtractor
	{
	private:
		FFormatNamedArguments& Arguments;
	public:
		inline  FTextFormatArgsPropertyExtractor(FFormatNamedArguments& InArguments) : Arguments(InArguments)
		{
		}

		inline virtual void AddProperty(const FUtf8StringView& PropertyName, const FStringView& PropertyValue) override
		{
			Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(FText::FromString(PropertyValue.GetData())));
		}

		inline virtual void AddProperty(const FUtf8StringView& PropertyName, const FUtf8StringView& PropertyValue)  override
		{
			Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(FText::FromStringView(UTF8_TO_TCHAR(PropertyValue.GetData()))));
		}

		inline virtual void AddProperty(const FUtf8StringView& PropertyName, const int64 PropertyValue) override
		{
			Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(PropertyValue));
		}

		inline virtual void AddProperty(const FUtf8StringView& PropertyName, const int32 PropertyValue) override
		{
			Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(PropertyValue));
		}

		inline virtual void AddProperty(const FUtf8StringView& PropertyName, const float PropertyValue) override
		{
			Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(PropertyValue));
		}

		inline virtual void AddProperty(const FUtf8StringView& PropertyName, const double PropertyValue) override
		{
			Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(PropertyValue));
		}

		inline virtual void AddProperty(const FUtf8StringView& PropertyName, const FText& PropertyValue) override
		{
			Arguments.Add(UTF8_TO_TCHAR(PropertyName.GetData()), FFormatArgumentValue(PropertyValue));
		}
	};

	inline void SerializeBasicToCb(FCbWriter& Writer, const FUtf8StringView& PropertyName, const FStringView& Value)
	{
		Writer.AddString(PropertyName, Value);
	}
	inline void SerializeBasicToCb(FCbWriter& Writer, const FUtf8StringView& PropertyName, const FUtf8StringView& Value)
	{
		Writer.AddString(PropertyName, Value);
	}
	inline void SerializeBasicToCb(FCbWriter& Writer, const FUtf8StringView& PropertyName, const int32& Value)
	{
		Writer.AddInteger(PropertyName, Value);
	}
	inline void SerializeBasicToCb(FCbWriter& Writer, const FUtf8StringView& PropertyName, const uint32& Value)
	{
		Writer.AddInteger(PropertyName, Value);
	}
	inline void SerializeBasicToCb(FCbWriter& Writer, const FUtf8StringView& PropertyName, const int64& Value)
	{
		Writer.AddInteger(PropertyName, Value);
	}
	inline void SerializeBasicToCb(FCbWriter& Writer, const FUtf8StringView& PropertyName, const uint64& Value)
	{
		Writer.AddInteger(PropertyName, Value);
	}
	inline void SerializeBasicToCb(FCbWriter& Writer, const FUtf8StringView& PropertyName, const FText& Value)
	{
		Writer.AddString(PropertyName, Value.ToString());
	}

	CORE_API void SerializeForLog(FCbWriter& Writer, const FError& Error);

} // namespace UnifiedError



CORE_API FString LexToString(const UE::UnifiedError::FError& Error);
/*

CORE_API constexpr uint32 GetTypeIdHash(const TCHAR* TypeName)
{
	return FCrc::StrCrc32(GetData(S));
}
*/





#define DECLARE_ERROR_MODULE(ModuleName, ModuleId) \
	namespace UE::UnifiedError { namespace ModuleName {\
		inline const int32 StaticModuleId = UE::UnifiedError::FErrorRegistry::Get().RegisterModule(TEXTVIEW(#ModuleName));\
		static constexpr FAnsiStringView StaticModuleName = ANSITEXTVIEW(#ModuleName);\
	}}


#define DECLARE_ERROR_INTERNAL(ErrorName, ErrorCode, ModuleName, FormatString) \
	namespace UE::UnifiedError { namespace ModuleName { namespace ErrorName {\
			static constexpr FAnsiStringView StaticErrorName = ANSITEXTVIEW(#ErrorName);\
			inline TRefCountPtr<const FStaticErrorDetails> GetStaticErrorDetails() \
			{\
				static FStaticErrorDetails StaticErrorDetails(StaticErrorName, UE::UnifiedError::ModuleName::StaticModuleName, FormatString);\
				return TRefCountPtr<const FStaticErrorDetails>(&StaticErrorDetails);\
			}\
			inline const int32 ErrorCodeId = UE::UnifiedError::FErrorRegistry::Get().RegisterErrorCode(TEXTVIEW(#ErrorName), UE::UnifiedError::ModuleName::StaticModuleId, ErrorCode);\
			FORCEINLINE int32 GetErrorCodeId() \
			{\
				return ErrorCodeId;\
			}\
	}}}


#define DECLARE_ERROR(ErrorName, ErrorCode, ModuleName, FormatString) \
	DECLARE_ERROR_INTERNAL(ErrorName, ErrorCode, ModuleName, FormatString) \
	namespace UE::UnifiedError { namespace ModuleName { namespace ErrorName {\
			FORCEINLINE FError MakeError() { return FError(UE::UnifiedError::ModuleName::StaticModuleId, GetErrorCodeId(), TRefCountPtr<const UE::UnifiedError::FManditoryErrorDetails>(GetStaticErrorDetails().GetReference())); }\
			inline const FError& GetStaticError() \
			{\
				static FError StaticError = MakeError();\
				return StaticError;\
			}\
	}}}


	// TODO: Daniel, $format below should be $formatns and $format

#define DECLARE_ERROR_ONEPARAM(ErrorName, ErrorCode, ModuleName, FormatString, ParamOneType, ParamOneName, ParamOneDefault) \
	DECLARE_ERROR_INTERNAL(ErrorName, ErrorCode, ModuleName, FText::FromString(UTF8TEXT("{"#ModuleName"_F"#ErrorName"}")) ) \
	namespace UE::UnifiedError { namespace ModuleName { \
			struct F##ErrorName \
			{\
				ParamOneType ParamOneName;\
			};\
	}}\
	DECLARE_ERRORSTRUCT_FEATURES(ModuleName, F##ErrorName);\
	inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::ModuleName::F##ErrorName& Context)\
	{\
		Writer.BeginObject();\
		Writer.AddString(ANSITEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::ModuleName::F##ErrorName>::GetErrorContextTypeNameAsString());\
		Writer.AddString(ANSITEXTVIEW("$format"), FormatString.ToString());\
		UE::UnifiedError::SerializeBasicToCb(Writer, ANSITEXTVIEW(#ParamOneName), Context.ParamOneName);\
		Writer.EndObject();\
	}\
	namespace UE::UnifiedError { namespace ModuleName { \
	inline void GatherPropertiesForError(const UE::UnifiedError::FError& Error, const UE::UnifiedError::ModuleName::F##ErrorName& Context, UE::UnifiedError::IErrorPropertyExtractor& PropertyExtractor) \
	{ \
		PropertyExtractor.AddProperty(ANSITEXTVIEW(#ParamOneName), Context.ParamOneName);\
	}\
	namespace ErrorName { \
			inline FError MakeError(ParamOneType ParamOneName = ParamOneDefault) \
			{ \
				FError Error = FError(UE::UnifiedError::ModuleName::StaticModuleId, UE::UnifiedError::ModuleName::ErrorName::GetErrorCodeId(), UE::UnifiedError::ModuleName::ErrorName::GetStaticErrorDetails().GetReference()); \
				F##ErrorName Context = {ParamOneName}; \
				Error.PushErrorContext(MoveTemp(Context)); \
				return Error; \
			} \
			inline const FError& GetStaticError() \
			{\
				static FError StaticError = MakeError();\
				return StaticError;\
			}\
	}}}
