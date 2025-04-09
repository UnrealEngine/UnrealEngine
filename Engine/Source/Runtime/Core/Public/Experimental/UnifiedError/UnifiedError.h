// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"
#include "Containers/Utf8String.h"
#include "Containers/StringView.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Templates/RefCounting.h"

#define DECLARE_ERROR_DETAILS_INTERNAL(DetailsNamespace, TypeName)\
	static uint32 StaticGetErrorDetailsTypeId() \
	{ \
		return StaticDetailsTypeId;\
	}\
	virtual uint32 GetErrorDetailsTypeId() const \
	{ \
		return StaticGetErrorDetailsTypeId(); \
	}



#define DECLARE_FERROR_DETAILS_ABSTRACT(DetailsNamespace, TypeName)\
	public:\
	inline static const uint32 StaticDetailsTypeId = UE::UnifiedError::FErrorDetailsRegistry::Get().RegisterDetails(ANSITEXTVIEW(#DetailsNamespace "::" #TypeName), nullptr);\
	DECLARE_ERROR_DETAILS_INTERNAL(DetailsNamespace, TypeName);
	

#define DECLARE_FERROR_DETAILS(DetailsNamespace, TypeName)\
	public:\
	friend IErrorDetails* Create();\
	inline static IErrorDetails* Create()\
	{\
		return new TypeName();\
	}\
	inline static const uint32 StaticDetailsTypeId = UE::UnifiedError::FErrorDetailsRegistry::Get().RegisterDetails(ANSITEXTVIEW(#DetailsNamespace "::" #TypeName), TFunction<IErrorDetails* ()>([]() -> IErrorDetails* { return DetailsNamespace::TypeName::Create(); }));\
	DECLARE_ERROR_DETAILS_INTERNAL(DetailsNamespace, TypeName);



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

	class IErrorDetails : public IRefCountedObject
	{
	public:
		CORE_API virtual ~IErrorDetails() = default;

		/// <summary>
		/// GetErrorFormatString; specifies the default error format string to be used when generating FError::GetErrorMessage.
		///	 The format string can specify any property exposed by any encapsulated IErrorDetails::GetErrorProperties.
		///  Example: GetErrorProperties adds Name:"ModuleId" Value:10. GetErrorFormatString returns "Module id was {ModuleId}".  Result "Module id was 10".
		/// </summary>
		/// <param name="Error"></param>
		/// <returns></returns>
		CORE_API virtual const FText& GetErrorFormatString(const FError& Error) const = 0;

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
		CORE_API virtual TRefCountPtr<const IErrorDetails> GetInnerErrorDetails() const { return nullptr; }

		/// <summary>
		/// SetInnerErrorDetails; Exposes inner error details to FError, if this ErrorDetails allows inner details
		/// </summary>
		/// <returns></returns>
		CORE_API virtual void SetInnerErrorDetails(TRefCountPtr<const IErrorDetails> ErrorDetails) { checkf(false, TEXT("SetInnerErrorDetails not implemented!")); }

		/// <summary>
		/// GetErrorDetialsTypeId; Simple type information for error details, generated using hash of details name
		///  See also: #define FERROR_DETAILS
		/// </summary>
		/// <returns></returns>
		virtual uint32 GetErrorDetailsTypeId() const = 0;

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
		DECLARE_FERROR_DETAILS(UnifiedError, FDynamicErrorDetails);
	private:
		TRefCountPtr<const IErrorDetails> InnerErrorDetails;
	public:
		CORE_API FDynamicErrorDetails(TRefCountPtr<const IErrorDetails> InInnerErrorDetails = nullptr);
		CORE_API virtual ~FDynamicErrorDetails();


		// IErrorDetails functions
		CORE_API virtual void SetInnerErrorDetails(TRefCountPtr<const IErrorDetails> InInnerErrorDetails);
		CORE_API virtual TRefCountPtr<const IErrorDetails> GetInnerErrorDetails() const { return InnerErrorDetails; }

		/// <summary>
		/// GetErrorFormatString; Pass through to the InnerErrorDetails.
		/// </summary>
		/// <param name="Error"></param>
		/// <returns></returns>
		CORE_API virtual const FText& GetErrorFormatString(const FError& Error) const override;

		/// <summary>
		/// GetErrorProperties; by default pass through to the InnerErrorDetails.
		///  It's expected FDynamicErrorDetails will be derived from and implement GetErrorProperties. 
		/// </summary>
		/// <param name="Error"></param>
		/// <param name="OutProperties"></param>
		CORE_API virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const override;
	};


	/// <summary>
	/// FDefaultErrorDetails; serializable FStaticErrorDetails standin. 
	///  This class is primarily used as a stand in for FStaticErrorDetails in cases of serialization over network or to disk.
	/// </summary>
	class FDefaultErrorDetails
	{
	private:
		FAnsiStringView ErrorName;
		FAnsiStringView ModuleName;
		FText ErrorFormatString;
	public:
		FDefaultErrorDetails() = default;

	};

	/// <summary>
	/// FStaticErrorDetails; static error details and members are statically allocated
	///  Every error which uses DEFINE_ERROR will have FStaticErrorDetails generated for it
	///  Can not rely on it to be available for every error as some Error conversion functions will not use pregenerated errors or error codesF
	///  Use FError::GetErrorDetails to discover FStaticErrorDetails
	/// </summary>
	class FStaticErrorDetails : public IErrorDetails
	{
		DECLARE_FERROR_DETAILS_ABSTRACT(UnifiedError,FStaticErrorDetails);
	private:
		const FAnsiStringView& ErrorName;
		const FAnsiStringView& ModuleName;
		FText ErrorFormatString;
	public:
		// TODO: convert AnsiStringView to UTF8StringView when c++ 20 is supported
		CORE_API FStaticErrorDetails(const FAnsiStringView& InErrorName, const FAnsiStringView& InModuleName, const FText& InErrorFormatString);

		CORE_API virtual ~FStaticErrorDetails() = default;

		/// <summary>
		/// GetErrorCodeString; Accessor for ErrorName.  
		///  Can be called directly on FStaticErrorDetails object.  
		///  See also: FError::GetErrorDetails
		/// </summary>
		/// <returns></returns>
		CORE_API const FAnsiStringView& GetErrorCodeString() const;

		/// <summary>
		/// GetModuleIdString; accessor for ModuleName.
		///  Can be called directly on FStaticErrorDetails object
		///  See also: FError::GetErrorDetails
		/// </summary>
		CORE_API const FAnsiStringView& GetModuleIdString() const;

		// IErrorDetails implementation

		/// <summary>
		/// GetErrorProperties;  Adds error properties exposed by this error details object to the OutProperties value
		///  FStaticErrorDetails includes error details all errors have ErrorCode, ModuleId, ErrorCodeString, ModuleIdString
		///  These can be used in any error format string see also GetErrorFormatString
		/// </summary>
		/// <param name="Error"></param>
		/// <param name="OutProperties"></param>
		CORE_API virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const;

		/// <summary>
		/// GetErrorFormatString; return the localized format text generated in DECLARE_ERROR macro.
		/// </summary>
		/// <param name="Error"></param>
		/// <returns></returns>
		CORE_API virtual const FText& GetErrorFormatString(const FError& Error) const final;




		// IRefCountedObject implementation
		//  FStaticErrorDetails is statically allocated, make sure it is never released.
		virtual FReturnedRefCountValue AddRef() const final { return FReturnedRefCountValue(10); }
		virtual uint32 Release() const final { return 10; }
		virtual uint32 GetRefCount() const final { return 10; }
	};

	class FError
	{
	private: 
		int32 ErrorCode;
		int32 ModuleId;
		TRefCountPtr<const IErrorDetails> ErrorDetails;
	public:
		CORE_API FError(int32 InModuleId, int32 InErrorCode, const IErrorDetails* InErrorDetails)
		{
			ErrorCode = InErrorCode;
			ModuleId = InModuleId;
			ErrorDetails = InErrorDetails;
		}
	public:
		CORE_API FError(FError&& InError)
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

		CORE_API FError(const FError& InError)
		{
			ErrorCode = InError.ErrorCode;
			ModuleId = InError.ModuleId;
			ErrorDetails = InError.ErrorDetails;
		}

		~FError()
		{
			Invalidate();
		}

		CORE_API void GetErrorProperties(IErrorPropertyExtractor& Visitor) const;

		CORE_API int32 GetErrorCode() const;
		CORE_API int32 GetModuleId() const;

		CORE_API const FAnsiStringView& GetErrorCodeString() const;
		CORE_API const FAnsiStringView& GetModuleIdString() const;

		CORE_API void PushErrorDetails(TRefCountPtr<IErrorDetails> InErrorDetails);

		CORE_API FText GetErrorMessage() const;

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

		CORE_API TRefCountPtr<const FStaticErrorDetails> GetStaticErrorDetails() const;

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

		FORCEINLINE void Invalidate()
		{
			ErrorCode = 0;
			ModuleId = 0;
			ErrorDetails = nullptr;/*
			if (ErrorDetails)
			{
				ErrorDetails->ReleaseRef();
				ErrorDetails = nullptr;
			}*/
		}
	private:
		friend CORE_API bool operator==(const FError& Error, const FError& OtherError);

		TRefCountPtr<const IErrorDetails> GetInnerMostErrorDetails() const;
	};


	CORE_API inline bool operator==(const FError& Error, const FError& OtherError)
	{
		if ((Error.ModuleId == OtherError.ModuleId) &&
			(Error.ErrorCode == OtherError.ErrorCode))
		{
			return true;
		}
		return false;
	}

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
		uint32 RegisterModule(const FStringView& ModuleName, uint32 ModuleId)
		{
			checkf(ModuleNameMap.Contains(ModuleId) == false, TEXT("Module %s and %s are trying to register under module id %d"), ModuleName.GetData(), *ModuleNameMap.FindRef(ModuleId), ModuleId);
			ModuleNameMap.Add(ModuleId, ModuleName.GetData());
			return ModuleId;
		}

		void RegisterErrorCode(const FStringView& ErrorName, uint32 ModuleId, uint32 ErrorCode)
		{
			int64 CombinedErrorCode = ((int64)ModuleId) << 32 | ErrorCode;
			checkf(ErrorCodeNameMap.Contains(CombinedErrorCode) == false, TEXT("Error %s and %s are trying to register under same error code %d"), ErrorName.GetData(), *ErrorCodeNameMap.FindRef(CombinedErrorCode), CombinedErrorCode);
			ErrorCodeNameMap.Add(CombinedErrorCode, ErrorName.GetData());
		}

	private:
		TMap<uint32, FString> ModuleNameMap;
		TMap<uint64, FString> ErrorCodeNameMap;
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




	CORE_API void SerializeForLog(FCbWriter& Writer, const FError& OnlineError);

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
		static constexpr uint32 StaticModuleId = ModuleId;\
		static constexpr FAnsiStringView StaticModuleName = ANSITEXTVIEW(#ModuleName);\
		FORCEINLINE int32 GetNextErrorCode()  \
		{\
			static int32 ErrorCodeCounter = 0;\
			++ErrorCodeCounter;\
			return ErrorCodeCounter;\
		}\
	}}


#define DECLARE_ERROR_INTERNAL(ErrorName, ErrorCode, ModuleName, FormatString) \
	namespace UE::UnifiedError { namespace ModuleName { namespace ErrorName {\
			static constexpr FAnsiStringView StaticErrorName = ANSITEXTVIEW(#ErrorName);\
			FORCEINLINE const FStaticErrorDetails& GetStaticErrorDetails() \
			{\
				static FStaticErrorDetails StaticErrorDetails(StaticErrorName, UE::UnifiedError::ModuleName::StaticModuleName, FormatString);\
				return StaticErrorDetails;\
			}\
			FORCEINLINE int32 GetErrorCodeId() \
			{ \
				static int32 ErrorCodeId = ErrorCode < 0 ? UE::UnifiedError::ModuleName::GetNextErrorCode() : ErrorCode; \
				return ErrorCodeId; \
			} \
			static const int32 ErrorCodeId = GetErrorCodeId(); \
	}}}


#define DECLARE_ERROR(ErrorName, ErrorCode, ModuleName, FormatString) \
	DECLARE_ERROR_INTERNAL(ErrorName, ErrorCode, ModuleName, FormatString) \
	namespace UE::UnifiedError { namespace ModuleName { namespace ErrorName {\
			FORCEINLINE FError MakeError() { return FError(UE::UnifiedError::ModuleName::StaticModuleId, UE::UnifiedError::ModuleName::ErrorName::ErrorCodeId, &GetStaticErrorDetails()); }\
			FORCEINLINE const FError& GetStaticError() \
			{\
				static FError StaticError = MakeError();\
				return StaticError;\
			}\
	}}}

#define DEFINE_ERROR(ErrorName, ModuleName)


#define DECLARE_ERROR_ONEPARAM(ErrorName, ErrorCode, ModuleName, FormatString, ParamOneType, ParamOneName, ParamOneDefault) \
	DECLARE_ERROR_INTERNAL(ErrorName, ErrorCode, ModuleName, FormatString) \
	namespace UE::UnifiedError { namespace ModuleName { namespace ErrorName { \
			class FDetails : public FDynamicErrorDetails \
			{ \
				DECLARE_FERROR_DETAILS(ModuleName::ErrorName, FDetails)\
			private:\
				ParamOneType ParamOneName; \
				FDetails() : ParamOneName(ParamOneDefault) {}\
			public: \
				FDetails(const ParamOneType& In##ParamOneName, const IErrorDetails* InErrorDetails) : FDynamicErrorDetails(InErrorDetails) \
				{ \
					ParamOneName = In##ParamOneName; \
				} \
				virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const override \
				{ \
					OutProperties.AddProperty(UTF8TEXTVIEW(#ParamOneName), ParamOneName); \
					FDynamicErrorDetails::GetErrorProperties(Error, OutProperties); \
				} \
				const ParamOneType& Get##ParamOneName() const \
				{ \
					return ParamOneName; \
				} \
			}; \
			FORCEINLINE FError MakeError(ParamOneType ParamOneName = ParamOneDefault) \
			{ \
				FDetails* NewDetails = new FDetails(ParamOneName, &GetStaticErrorDetails()); \
				return FError(UE::UnifiedError::ModuleName::StaticModuleId, GetErrorCodeId(), NewDetails); \
			} \
			FORCEINLINE const FError& GetStaticError() \
			{\
				static FError StaticError = MakeError();\
				return StaticError;\
			}\
	}}}
