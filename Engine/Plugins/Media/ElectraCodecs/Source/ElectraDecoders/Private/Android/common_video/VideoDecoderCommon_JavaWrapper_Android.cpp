// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "common_video/VideoDecoderCommon_JavaWrapper_Android.h"
#include "AndroidCpuYuvCopy.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/IConsoleManager.h"
#include <atomic>

#if PLATFORM_ANDROID
#include "HAL/Platform.h"

#if (defined(USE_ANDROID_JNI_WITHOUT_GAMEACTIVITY) && USE_ANDROID_JNI_WITHOUT_GAMEACTIVITY != 0) || USE_ANDROID_JNI
#include "Android/AndroidPlatform.h"
#include "Android/AndroidJava.h"

#if UE_BUILD_SHIPPING
// always clear any exceptions in shipping
#define CHECK_JNI_RESULT(Id) if (Id == 0) { JEnv->ExceptionClear(); }
#else
#define CHECK_JNI_RESULT(Id)								\
	if (Id == 0)											\
	{														\
		if (!bIsOptional)									\
		{													\
			JEnv->ExceptionDescribe();						\
			checkf(Id != 0, TEXT("Failed to find " #Id));	\
		}													\
		JEnv->ExceptionClear();								\
	}
#endif

//----------------------------------------------------------------------------------------------------

class FElectraVideoDecoderCommonAndroidJava : public IElectraVideoDecoderCommonAndroidJava, public FJavaClassObject
{
public:

	FElectraVideoDecoderCommonAndroidJava();
	virtual ~FElectraVideoDecoderCommonAndroidJava();

	virtual int32 CreateDecoder(EElectraAndroidVideoCodec InCodec, bool bCpuYuvOutput) override;
	virtual int32 InitializeDecoder(const FCreateParameters& InCreateParams) override;
	virtual int32 SetOutputSurface(jobject InNewOutputSurface) override;
	virtual int32 ReleaseDecoder() override;
	virtual const FDecoderInformation* GetDecoderInformation() override;
	virtual int32 Start() override;
	virtual int32 Stop() override;
	virtual int32 Flush() override;
	virtual int32 Reset() override;
	virtual int32 DequeueInputBuffer(int32 InTimeoutUsec) override;
	virtual int32 QueueInputBuffer(int32 InBufferIndex, const void* InPrefixData, int32 InPrefixSize, const void* InAccessUnitData, int32 InAccessUnitSize, int64 InTimestampUSec) override;
	virtual int32 QueueCSDInputBuffer(int32 InBufferIndex, const void* InCSDData, int32 InCSDSize, int64 InTimestampUSec) override;
	virtual int32 QueueEOSInputBuffer(int32 InBufferIndex, int64 InTimestampUSec) override;
	virtual int32 GetOutputFormatInfo(FOutputFormatInfo& OutFormatInfo, int32 InOutputBufferIndex) override;
	virtual int32 DequeueOutputBuffer(FOutputBufferInfo& OutBufferInfo, int32 InTimeoutUsec) override;
	virtual int32 GetOutputBuffer(void*& OutBufferDataPtr, int32 OutBufferDataSize, const FOutputBufferInfo& InOutBufferInfo) override;
	virtual int32 ReleaseOutputBuffer(int32 BufferIndex, int32 ValidCount, bool bRender, int64 releaseAt) override;
	virtual EOutputImageResult RetainOutputImage(const FOutputBufferInfo& InBufferInfo, FOutputFormatInfo& OutFormatInfo) override;
	virtual EOutputImageResult CopyOutputImage(FOutputBufferInfo& InOutBufferInfo, const FOutputFormatInfo& InFormatInfo, const FOutputPlaneDestination (&InDestinations)[3]) override;
	virtual int32 ReleaseRetainedOutputBuffer(FOutputBufferInfo& InOutBufferInfo, const TCHAR* InError) override;
	virtual bool HasPendingOutputBuffers() override;
	virtual FString GetOutputError() override;

private:
	//-----------------------------------------------------------------------------
	/**
	 * Checks for and clears Java exceptions
	 *
	 * @param JEnv
	 */
	static void GClearException(JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv())
	{
		if (JEnv->ExceptionCheck())
		{
			JEnv->ExceptionDescribe();
			JEnv->ExceptionClear();
		}
	}

	static FName GetClassName()
	{
		return FName("com/epicgames/unreal/ElectraDecoderVideoCommon");
	}

	jfieldID FindField(JNIEnv* JEnv, jclass InClass, const ANSICHAR* InFieldName, const ANSICHAR* InFieldType, bool bIsOptional)
	{
		jfieldID Field = InClass == nullptr ? nullptr : JEnv->GetFieldID(InClass, InFieldName, InFieldType);
		CHECK_JNI_RESULT(Field);
		return Field;
	}

	jmethodID FindMethod(JNIEnv* JEnv, jclass InClass, const ANSICHAR* InMethodName, const ANSICHAR* InMethodSignature, bool bIsOptional)
	{
		jmethodID Method = InClass == nullptr ? nullptr : JEnv->GetMethodID(InClass, InMethodName, InMethodSignature);
		CHECK_JNI_RESULT(Method);
		return Method;
	}

	// Create a Java byte array. Must DeleteLocalRef() after use or handling over to Java.
	jbyteArray MakeJavaByteArray(const uint8* InData, int32 InNumBytes)
	{
		JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
		jbyteArray RawBuffer = JEnv->NewByteArray(InNumBytes);
		if (RawBuffer)
		{
			JEnv->SetByteArrayRegion(RawBuffer, 0, InNumBytes, reinterpret_cast<const jbyte*>(InData));
		}
		return RawBuffer;
	}

	template<typename ReturnType>
	ReturnType CallMethodNoVerify(FJavaClassMethod Method, ...);

	template<>
	void CallMethodNoVerify<void>(FJavaClassMethod Method, ...)
	{
		JNIEnv*	JEnv = AndroidJavaEnv::GetJavaEnv();
		va_list Params;
		va_start(Params, Method);
		JEnv->CallVoidMethodV(Object, Method.Method, Params);
		va_end(Params);
	}

	template<>
	bool CallMethodNoVerify<bool>(FJavaClassMethod Method, ...)
	{
		JNIEnv*	JEnv = AndroidJavaEnv::GetJavaEnv();
		va_list Params;
		va_start(Params, Method);
		bool RetVal = JEnv->CallBooleanMethodV(Object, Method.Method, Params);
		va_end(Params);
		return RetVal;
	}

	template<>
	int CallMethodNoVerify<int>(FJavaClassMethod Method, ...)
	{
		JNIEnv*	JEnv = AndroidJavaEnv::GetJavaEnv();
		va_list Params;
		va_start(Params, Method);
		int RetVal = JEnv->CallIntMethodV(Object, Method.Method, Params);
		va_end(Params);
		return RetVal;
	}

	template<>
	jobject CallMethodNoVerify<jobject>(FJavaClassMethod Method, ...)
	{
		JNIEnv*	JEnv = AndroidJavaEnv::GetJavaEnv();
		va_list Params;
		va_start(Params, Method);
		jobject val = JEnv->CallObjectMethodV(Object, Method.Method, Params);
		va_end(Params);
		jobject RetVal = JEnv->NewGlobalRef(val);
		JEnv->DeleteLocalRef(val);
		return RetVal;
	}

	template<>
	jobjectArray CallMethodNoVerify<jobjectArray>(FJavaClassMethod Method, ...)
	{
		JNIEnv*	JEnv = AndroidJavaEnv::GetJavaEnv();
		va_list Params;
		va_start(Params, Method);
		jobject val = JEnv->CallObjectMethodV(Object, Method.Method, Params);
		va_end(Params);
		jobjectArray RetVal = (jobjectArray)JEnv->NewGlobalRef(val);
		JEnv->DeleteLocalRef(val);
		return RetVal;
	}

	template<>
	int64 CallMethodNoVerify<int64>(FJavaClassMethod Method, ...)
	{
		JNIEnv*	JEnv = AndroidJavaEnv::GetJavaEnv();
		va_list Params;
		va_start(Params, Method);
		int64 RetVal = JEnv->CallLongMethodV(Object, Method.Method, Params);
		va_end(Params);
		return RetVal;
	}

	template<>
	FString CallMethodNoVerify<FString>(FJavaClassMethod Method, ...)
	{
		JNIEnv*	JEnv = AndroidJavaEnv::GetJavaEnv();
		va_list Params;
		va_start(Params, Method);
		jstring RetVal = static_cast<jstring>(
			JEnv->CallObjectMethodV(Object, Method.Method, Params));
		va_end(Params);
		auto Result = FJavaHelper::FStringFromLocalRef(JEnv, RetVal);
		return Result;
	}

	void SetupDecoderInformation();

	int32 release();

public:
	// ElectraDecoderVideoCommon methods
	FJavaClassMethod	CreateDecoderFN;
	FJavaClassMethod	ReleaseDecoderFN;
	FJavaClassMethod	ConfigureDecoderFN;
	FJavaClassMethod	SetOutputSurfaceFN;
	FJavaClassMethod	ReleaseFN;
	FJavaClassMethod	StartFN;
	FJavaClassMethod	StopFN;
	FJavaClassMethod	FlushFN;
	FJavaClassMethod	ResetFN;
	FJavaClassMethod	DequeueInputBufferFN;
	FJavaClassMethod	QueueInputBufferFN;
	FJavaClassMethod	QueueCSDInputBufferFN;
	FJavaClassMethod	QueueEOSInputBufferFN;
	FJavaClassMethod	GetDecoderInformationFN;
	FJavaClassMethod	GetOutputFormatInfoFN;
	FJavaClassMethod	DequeueOutputBufferFN;
	FJavaClassMethod	GetOutputBufferFN;
	FJavaClassMethod	GetOutputImageFN;
	FJavaClassMethod	ReleaseOutputBufferFN;

	// FCreateParameters JNI bindings
	jclass				FCreateParametersClass;
	jmethodID			FCreateParametersCTOR;
	jfieldID			FCreateParameters_MaxWidth;
	jfieldID			FCreateParameters_MaxHeight;
	jfieldID			FCreateParameters_MaxFPS;
	jfieldID			FCreateParameters_Width;
	jfieldID			FCreateParameters_Height;
	jfieldID			FCreateParameters_bNeedSecure;
	jfieldID			FCreateParameters_bNeedTunneling;
	jfieldID			FCreateParameters_CSD0;
	jfieldID			FCreateParameters_CSD1;
	jfieldID			FCreateParameters_NativeDecoderID;
	jfieldID			FCreateParameters_VideoCodecSurface;
	jfieldID			FCreateParameters_bSurfaceIsView;

	// FDecoderInformation JNI bindings
	jclass				FDecoderInformationClass;
	jfieldID			FDecoderInformation_bIsAdaptive;
	jfieldID			FDecoderInformation_ApiLevel;
	jfieldID			FDecoderInformation_bCanUse_SetOutputSurface;

	// FOutputFormatInfo JNI bindings
	jclass				FOutputFormatInfoClass;
	jfieldID			FOutputFormatInfo_Width;
	jfieldID			FOutputFormatInfo_Height;
	jfieldID			FOutputFormatInfo_CropTop;
	jfieldID			FOutputFormatInfo_CropBottom;
	jfieldID			FOutputFormatInfo_CropLeft;
	jfieldID			FOutputFormatInfo_CropRight;
	jfieldID			FOutputFormatInfo_Stride;
	jfieldID			FOutputFormatInfo_SliceHeight;
	jfieldID			FOutputFormatInfo_ColorFormat;
	jfieldID			FOutputFormatInfo_ColorTransfer;
	jfieldID			FOutputFormatInfo_ColorRange;
	jfieldID			FOutputFormatInfo_ColorStandard;

	// FOutputBufferInfo JNI bindings
	jclass				FOutputBufferInfoClass;
	jfieldID			FOutputBufferInfo_BufferIndex;
	jfieldID			FOutputBufferInfo_PresentationTimestamp;
	jfieldID			FOutputBufferInfo_Size;
	jfieldID			FOutputBufferInfo_bIsEOS;
	jfieldID			FOutputBufferInfo_bIsConfig;

	// android.media.Image methods
	jmethodID			ImageFormatFN;
	jmethodID			ImageWidthFN;
	jmethodID			ImageHeightFN;
	jmethodID			ImageTimestampFN;
	jmethodID			ImageCropFN;
	jmethodID			ImagePlanesFN;
	jmethodID			ImageCloseFN;

	// android.media.Image.Plane methods
	jmethodID			PlaneBufferFN;
	jmethodID			PlaneRowStrideFN;
	jmethodID			PlanePixelStrideFN;

	// java.nio.Buffer methods
	jmethodID			BufferPositionFN;
	jmethodID			BufferRemainingFN;

	// android.graphics.Rect fields
	jfieldID			CropLeftID;
	jfieldID			CropTopID;
	jfieldID			CropRightID;
	jfieldID			CropBottomID;

	// Decoder state
	FCriticalSection				Lock;
	TUniquePtr<FDecoderInformation>	CurrentDecoderInformation;
	// Read without the lock by the retained-lease early-outs.
	std::atomic<int32>				CurrentValidCount = 0;
	bool							bHaveDecoder = false;
	bool							bIsStarted = false;

	// Retained output state
	bool							bUseCpuYuvOutput = false;
	int32							CpuYuvFailureTest = 0;
	int32							PendingOutputBuffers = 0;
	FString							OutputError;
};

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarElectraAndroidCpuYuvFailureTest(
	TEXT("Electra.AndroidCpuYuvFailureTest"),
	0,
	TEXT("Injects a CPU YUV decoder failure for testing. 1: no hardware decoder found; 2: every decoder rejects\n")
	TEXT("configuration; 3: every output copy fails. Applied at decoder creation."),
	ECVF_Default);
#endif


IElectraVideoDecoderCommonAndroidJava::EOutputImageResult FElectraVideoDecoderCommonAndroidJava::RetainOutputImage(const FOutputBufferInfo& InBufferInfo, FOutputFormatInfo& OutFormatInfo)
{
	FScopeLock Guard(&Lock);
	if (!bUseCpuYuvOutput || !bHaveDecoder || !bIsStarted || InBufferInfo.BufferIndex < 0 || InBufferInfo.ValidCount != CurrentValidCount)
	{
		return EOutputImageResult::Cancelled;
	}
	if (GetOutputFormatInfo(OutFormatInfo, InBufferInfo.BufferIndex) != 0 || OutFormatInfo.Width <= 0 || OutFormatInfo.Height <= 0 ||
		OutFormatInfo.CropLeft < 0 || OutFormatInfo.CropTop < 0 || OutFormatInfo.CropRight < OutFormatInfo.CropLeft || OutFormatInfo.CropBottom < OutFormatInfo.CropTop ||
		OutFormatInfo.CropRight >= OutFormatInfo.Width || OutFormatInfo.CropBottom >= OutFormatInfo.Height ||
		((OutFormatInfo.CropLeft | OutFormatInfo.CropTop) & 1) != 0 || OutFormatInfo.ColorTransfer == 6 || OutFormatInfo.ColorTransfer == 7)
	{
		OutputError = TEXT("CPU YUV: invalid output geometry, odd crop origin or unsupported HDR transfer");
		return EOutputImageResult::Failed;
	}
	++PendingOutputBuffers;
	return EOutputImageResult::Succeeded;
}

bool FElectraVideoDecoderCommonAndroidJava::HasPendingOutputBuffers()
{
	FScopeLock Guard(&Lock);
	return bUseCpuYuvOutput && PendingOutputBuffers != 0;
}

FString FElectraVideoDecoderCommonAndroidJava::GetOutputError()
{
	FScopeLock Guard(&Lock);
	return bUseCpuYuvOutput ? OutputError : FString();
}

int32 FElectraVideoDecoderCommonAndroidJava::ReleaseRetainedOutputBuffer(FOutputBufferInfo& InOutBufferInfo, const TCHAR* InError)
{
	// Teardown bumps the count before its JNI call, so a dead lease needs neither the lock nor its error recorded.
	if (InOutBufferInfo.BufferIndex >= 0 && InOutBufferInfo.ValidCount != CurrentValidCount.load())
	{
		InOutBufferInfo.BufferIndex = -1;
		return 0;
	}
	FScopeLock Guard(&Lock);
	if (!bUseCpuYuvOutput)
	{
		return 1;
	}
	if (InError)
	{
		OutputError = InError;
	}
	if (InOutBufferInfo.BufferIndex < 0)
	{
		return 0;
	}
	const int32 BufferIndex = InOutBufferInfo.BufferIndex;
	InOutBufferInfo.BufferIndex = -1;
	if (InOutBufferInfo.ValidCount == CurrentValidCount)
	{
		--PendingOutputBuffers;
		const int32 Result = ReleaseOutputBuffer(BufferIndex, InOutBufferInfo.ValidCount, false, -1);
		if (Result != 0 && !InError)
		{
			OutputError = TEXT("Failed to release retained decoder output");
		}
		return Result;
	}
	return 0;
}

IElectraVideoDecoderCommonAndroidJava::EOutputImageResult FElectraVideoDecoderCommonAndroidJava::CopyOutputImage(FOutputBufferInfo& InOutBufferInfo, const FOutputFormatInfo& InFormatInfo, const FOutputPlaneDestination (&InDestinations)[3])
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ElectraAndroid_CpuYuvAcquireCopyRelease);
	using EResult = EOutputImageResult;
	if (InOutBufferInfo.BufferIndex >= 0 && InOutBufferInfo.ValidCount != CurrentValidCount.load())
	{
		InOutBufferInfo.BufferIndex = -1;
		return EResult::Cancelled;
	}
	FScopeLock Guard(&Lock);
	if (!bUseCpuYuvOutput || InOutBufferInfo.BufferIndex < 0)
	{
		return EResult::Cancelled;
	}
	if (!bHaveDecoder || !bIsStarted || InOutBufferInfo.ValidCount != CurrentValidCount)
	{
		ReleaseRetainedOutputBuffer(InOutBufferInfo, nullptr);
		return EResult::Cancelled;
	}
	if (CpuYuvFailureTest == 3)
	{
		ReleaseRetainedOutputBuffer(InOutBufferInfo, TEXT("CPU YUV: failure test: output copy failed"));
		return EResult::Failed;
	}
	JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
	if (JEnv->PushLocalFrame(32) < 0)
	{
		JEnv->ExceptionClear();
		OutputError = TEXT("CPU YUV: could not allocate JNI local frame");
		ReleaseRetainedOutputBuffer(InOutBufferInfo, nullptr);
		return EResult::Failed;
	}
	jobject Image = JEnv->CallObjectMethod(Object, GetOutputImageFN.Method, InOutBufferInfo.BufferIndex);
	bool bSuccess = false;
	if (!JEnv->ExceptionCheck() && Image)
	{
		bSuccess = [&]()
		{
			const int32 ImageFormat = JEnv->CallIntMethod(Image, ImageFormatFN);
			if (JEnv->ExceptionCheck())
			{
				return false;
			}
			const int32 Width = JEnv->CallIntMethod(Image, ImageWidthFN);
			if (JEnv->ExceptionCheck())
			{
				return false;
			}
			const int32 Height = JEnv->CallIntMethod(Image, ImageHeightFN);
			if (JEnv->ExceptionCheck())
			{
				return false;
			}
			const int64 Timestamp = JEnv->CallLongMethod(Image, ImageTimestampFN);
			if (JEnv->ExceptionCheck())
			{
				return false;
			}
			jobject Crop = JEnv->CallObjectMethod(Image, ImageCropFN);
			if (JEnv->ExceptionCheck())
			{
				return false;
			}
			jobjectArray Planes = static_cast<jobjectArray>(JEnv->CallObjectMethod(Image, ImagePlanesFN));
			if (JEnv->ExceptionCheck() || !Crop || !Planes || JEnv->GetArrayLength(Planes) != 3 || ImageFormat != 35 ||
				Width != InFormatInfo.Width || Height != InFormatInfo.Height || Timestamp / 1000 != InOutBufferInfo.PresentationTimestamp)
			{
				return false;
			}
			const int32 Left = JEnv->GetIntField(Crop, CropLeftID);
			const int32 Top = JEnv->GetIntField(Crop, CropTopID);
			const int32 Right = JEnv->GetIntField(Crop, CropRightID);
			const int32 Bottom = JEnv->GetIntField(Crop, CropBottomID);
			if (JEnv->ExceptionCheck() || Left != InFormatInfo.CropLeft || Top != InFormatInfo.CropTop ||
				int64(Right) != int64(InFormatInfo.CropRight) + 1 || int64(Bottom) != int64(InFormatInfo.CropBottom) + 1)
			{
				return false;
			}
			ElectraCpuYuvCopy::FSource Sources[3];
			ElectraCpuYuvCopy::FDestination Targets[3];
			const FIntPoint Dim(InFormatInfo.CropRight - InFormatInfo.CropLeft + 1, InFormatInfo.CropBottom - InFormatInfo.CropTop + 1);
			for (int32 PlaneIndex = 0; PlaneIndex < 3; ++PlaneIndex)
			{
				jobject Plane = JEnv->GetObjectArrayElement(Planes, PlaneIndex);
				if (!Plane || JEnv->ExceptionCheck())
				{
					return false;
				}
				jobject Buffer = JEnv->CallObjectMethod(Plane, PlaneBufferFN);
				if (JEnv->ExceptionCheck() || !Buffer)
				{
					return false;
				}
				const int32 RowStride = JEnv->CallIntMethod(Plane, PlaneRowStrideFN);
				if (JEnv->ExceptionCheck())
				{
					return false;
				}
				const int32 PixelStride = JEnv->CallIntMethod(Plane, PlanePixelStrideFN);
				if (JEnv->ExceptionCheck())
				{
					return false;
				}
				if (!Buffer || JEnv->ExceptionCheck())
				{
					return false;
				}
				const int32 Position = JEnv->CallIntMethod(Buffer, BufferPositionFN);
				if (JEnv->ExceptionCheck())
				{
					return false;
				}
				const int32 Remaining = JEnv->CallIntMethod(Buffer, BufferRemainingFN);
				if (JEnv->ExceptionCheck())
				{
					return false;
				}
				const uint8* Base = static_cast<const uint8*>(JEnv->GetDirectBufferAddress(Buffer));
				const int64 Capacity = JEnv->GetDirectBufferCapacity(Buffer);
				const int32 Scale = PlaneIndex == 0 ? 1 : 2;
				if (JEnv->ExceptionCheck() || !ElectraCpuYuvCopy::MakeSource(Sources[PlaneIndex], Base, Capacity, Position, Remaining,
					RowStride, PixelStride, Left / Scale, Top / Scale, Dim.X / Scale + Dim.X % Scale, Dim.Y / Scale + Dim.Y % Scale))
				{
					return false;
				}
				Targets[PlaneIndex] = {InDestinations[PlaneIndex].Data, InDestinations[PlaneIndex].ByteCount, InDestinations[PlaneIndex].Stride};
			}
			TRACE_CPUPROFILER_EVENT_SCOPE(ElectraAndroid_CpuYuvPixelCopy);
			return ElectraCpuYuvCopy::Copy(Sources, Targets);
		}();
	}
	if (JEnv->ExceptionCheck())
	{
		JEnv->ExceptionClear();
		bSuccess = false;
	}
	if (Image)
	{
		JEnv->CallVoidMethod(Image, ImageCloseFN);
		if (JEnv->ExceptionCheck())
		{
			JEnv->ExceptionClear();
			bSuccess = false;
		}
	}
	if (ReleaseRetainedOutputBuffer(InOutBufferInfo, nullptr) != 0)
	{
		bSuccess = false;
	}
	JEnv->PopLocalFrame(nullptr);
	if (!bSuccess)
	{
		OutputError = TEXT("CPU YUV: unsupported Image format, geometry, plane bounds, timestamp, or output release failure");
	}
	return bSuccess ? EResult::Succeeded : EResult::Failed;
}

//-----------------------------------------------------------------------------
/**
 * Create a Java video decoder wrapper.
 *
 * @return Decoder wrapper instance.
 */
TSharedPtr<IElectraVideoDecoderCommonAndroidJava, ESPMode::ThreadSafe> IElectraVideoDecoderCommonAndroidJava::Create()
{
	return MakeShared<FElectraVideoDecoderCommonAndroidJava>();
}


//-----------------------------------------------------------------------------
/**
 * CTOR
 */
FElectraVideoDecoderCommonAndroidJava::FElectraVideoDecoderCommonAndroidJava()
	: FJavaClassObject(GetClassName(), "()V")
	, CreateDecoderFN(GetClassMethod("CreateDecoder", "(IZI)I"))
	, ReleaseDecoderFN(GetClassMethod("ReleaseDecoder", "()I"))
	, ConfigureDecoderFN(GetClassMethod("ConfigureDecoder", "(Lcom/epicgames/unreal/ElectraDecoderVideoCommon$FCreateParameters;)I"))
	, SetOutputSurfaceFN(GetClassMethod("SetOutputSurface", "(Landroid/view/Surface;)I"))
	, ReleaseFN(GetClassMethod("release", "()I"))
	, StartFN(GetClassMethod("Start", "()I"))
	, StopFN(GetClassMethod("Stop", "()I"))
	, FlushFN(GetClassMethod("Flush", "()I"))
	, ResetFN(GetClassMethod("Reset", "()I"))
	, DequeueInputBufferFN(GetClassMethod("DequeueInputBuffer", "(I)I"))
	, QueueInputBufferFN(GetClassMethod("QueueInputBuffer", "(IJ[B)I"))
	, QueueCSDInputBufferFN(GetClassMethod("QueueCSDInputBuffer", "(IJ[B)I"))
	, QueueEOSInputBufferFN(GetClassMethod("QueueEOSInputBuffer", "(IJ)I"))
	, GetDecoderInformationFN(GetClassMethod("GetDecoderInformation", "()Lcom/epicgames/unreal/ElectraDecoderVideoCommon$FDecoderInformation;"))
	, GetOutputFormatInfoFN(GetClassMethod("GetOutputFormatInfo", "(I)Lcom/epicgames/unreal/ElectraDecoderVideoCommon$FOutputFormatInfo;"))
	, DequeueOutputBufferFN(GetClassMethod("DequeueOutputBuffer", "(I)Lcom/epicgames/unreal/ElectraDecoderVideoCommon$FOutputBufferInfo;"))
	, GetOutputBufferFN(GetClassMethod("GetOutputBuffer", "(I)[B"))
	, GetOutputImageFN(GetClassMethod("GetOutputImage", "(I)Landroid/media/Image;"))
	, ReleaseOutputBufferFN(GetClassMethod("ReleaseOutputBuffer", "(IZJ)I"))
{
	JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();

	// Get field IDs for FCreateParameters class members
	jclass localCreateParametersClass = AndroidJavaEnv::FindJavaClass("com/epicgames/unreal/ElectraDecoderVideoCommon$FCreateParameters");
	FCreateParametersClass = (jclass)JEnv->NewGlobalRef(localCreateParametersClass);
	JEnv->DeleteLocalRef(localCreateParametersClass);
	FCreateParametersCTOR = FindMethod(JEnv, FCreateParametersClass, "<init>", "()V", false);
	FCreateParameters_MaxWidth = FindField(JEnv, FCreateParametersClass, "MaxWidth", "I", false);
	FCreateParameters_MaxHeight = FindField(JEnv, FCreateParametersClass, "MaxHeight", "I", false);
	FCreateParameters_MaxFPS = FindField(JEnv, FCreateParametersClass, "MaxFPS", "I", false);
	FCreateParameters_Width = FindField(JEnv, FCreateParametersClass, "Width", "I", false);
	FCreateParameters_Height = FindField(JEnv, FCreateParametersClass, "Height", "I", false);
	FCreateParameters_bNeedSecure = FindField(JEnv, FCreateParametersClass, "bNeedSecure", "Z", false);
	FCreateParameters_bNeedTunneling = FindField(JEnv, FCreateParametersClass, "bNeedTunneling", "Z", false);
	FCreateParameters_CSD0 = FindField(JEnv, FCreateParametersClass, "CSD0", "[B", false);
	FCreateParameters_CSD1 = FindField(JEnv, FCreateParametersClass, "CSD1", "[B", false);
	FCreateParameters_NativeDecoderID = FindField(JEnv, FCreateParametersClass, "NativeDecoderID", "I", false);
	FCreateParameters_VideoCodecSurface = FindField(JEnv, FCreateParametersClass, "VideoCodecSurface", "Landroid/view/Surface;", false);
	FCreateParameters_bSurfaceIsView = FindField(JEnv, FCreateParametersClass, "bSurfaceIsView", "Z", false);

	// Get field IDs for FDecoderInformation class members
	jclass localDecoderInformationClass = AndroidJavaEnv::FindJavaClass("com/epicgames/unreal/ElectraDecoderVideoCommon$FDecoderInformation");
	FDecoderInformationClass = (jclass)JEnv->NewGlobalRef(localDecoderInformationClass);
	JEnv->DeleteLocalRef(localDecoderInformationClass);
	FDecoderInformation_bIsAdaptive = FindField(JEnv, FDecoderInformationClass, "bIsAdaptive", "Z", false);
	FDecoderInformation_ApiLevel = FindField(JEnv, FDecoderInformationClass, "ApiLevel", "I", false);
	FDecoderInformation_bCanUse_SetOutputSurface = FindField(JEnv, FDecoderInformationClass, "bCanUse_SetOutputSurface", "Z", false);

	// Get field IDs for FOutputFormatInfo class members
	jclass localOutputFormatInfoClass = AndroidJavaEnv::FindJavaClass("com/epicgames/unreal/ElectraDecoderVideoCommon$FOutputFormatInfo");
	FOutputFormatInfoClass = (jclass)JEnv->NewGlobalRef(localOutputFormatInfoClass);
	JEnv->DeleteLocalRef(localOutputFormatInfoClass);
	FOutputFormatInfo_Width = FindField(JEnv, FOutputFormatInfoClass, "Width", "I", false);
	FOutputFormatInfo_Height = FindField(JEnv, FOutputFormatInfoClass, "Height", "I", false);
	FOutputFormatInfo_CropTop = FindField(JEnv, FOutputFormatInfoClass, "CropTop", "I", false);
	FOutputFormatInfo_CropBottom = FindField(JEnv, FOutputFormatInfoClass, "CropBottom", "I", false);
	FOutputFormatInfo_CropLeft = FindField(JEnv, FOutputFormatInfoClass, "CropLeft", "I", false);
	FOutputFormatInfo_CropRight = FindField(JEnv, FOutputFormatInfoClass, "CropRight", "I", false);
	FOutputFormatInfo_Stride = FindField(JEnv, FOutputFormatInfoClass, "Stride", "I", false);
	FOutputFormatInfo_SliceHeight = FindField(JEnv, FOutputFormatInfoClass, "SliceHeight", "I", false);
	FOutputFormatInfo_ColorFormat = FindField(JEnv, FOutputFormatInfoClass, "ColorFormat", "I", false);
	FOutputFormatInfo_ColorTransfer = FindField(JEnv, FOutputFormatInfoClass, "ColorTransfer", "I", false);
	FOutputFormatInfo_ColorRange = FindField(JEnv, FOutputFormatInfoClass, "ColorRange", "I", false);
	FOutputFormatInfo_ColorStandard = FindField(JEnv, FOutputFormatInfoClass, "ColorStandard", "I", false);

	// Get field IDs for FOutputBufferInfo class members
	jclass localOutputBufferInfoClass = AndroidJavaEnv::FindJavaClass("com/epicgames/unreal/ElectraDecoderVideoCommon$FOutputBufferInfo");
	FOutputBufferInfoClass = (jclass)JEnv->NewGlobalRef(localOutputBufferInfoClass);
	JEnv->DeleteLocalRef(localOutputBufferInfoClass);
	FOutputBufferInfo_BufferIndex = FindField(JEnv, FOutputBufferInfoClass, "BufferIndex", "I", false);
	FOutputBufferInfo_PresentationTimestamp = FindField(JEnv, FOutputBufferInfoClass, "PresentationTimestamp", "J", false);
	FOutputBufferInfo_Size = FindField(JEnv, FOutputBufferInfoClass, "Size", "I", false);
	FOutputBufferInfo_bIsEOS = FindField(JEnv, FOutputBufferInfoClass, "bIsEOS", "Z", false);
	FOutputBufferInfo_bIsConfig = FindField(JEnv, FOutputBufferInfoClass, "bIsConfig", "Z", false);

	// Android framework classes are boot-loaded; their method/field IDs remain valid.
	auto Method = [JEnv](const char* ClassName, const char* Name, const char* Signature)
	{
		jclass Class = JEnv->FindClass(ClassName);
		jmethodID ID = JEnv->GetMethodID(Class, Name, Signature);
		JEnv->DeleteLocalRef(Class);
		return ID;
	};
	ImageFormatFN = Method("android/media/Image", "getFormat", "()I");
	ImageWidthFN = Method("android/media/Image", "getWidth", "()I");
	ImageHeightFN = Method("android/media/Image", "getHeight", "()I");
	ImageTimestampFN = Method("android/media/Image", "getTimestamp", "()J");
	ImageCropFN = Method("android/media/Image", "getCropRect", "()Landroid/graphics/Rect;");
	ImagePlanesFN = Method("android/media/Image", "getPlanes", "()[Landroid/media/Image$Plane;");
	ImageCloseFN = Method("android/media/Image", "close", "()V");

	PlaneBufferFN = Method("android/media/Image$Plane", "getBuffer", "()Ljava/nio/ByteBuffer;");
	PlaneRowStrideFN = Method("android/media/Image$Plane", "getRowStride", "()I");
	PlanePixelStrideFN = Method("android/media/Image$Plane", "getPixelStride", "()I");

	BufferPositionFN = Method("java/nio/Buffer", "position", "()I");
	BufferRemainingFN = Method("java/nio/Buffer", "remaining", "()I");

	jclass RectClass = JEnv->FindClass("android/graphics/Rect");
	CropLeftID = JEnv->GetFieldID(RectClass, "left", "I");
	CropTopID = JEnv->GetFieldID(RectClass, "top", "I");
	CropRightID = JEnv->GetFieldID(RectClass, "right", "I");
	CropBottomID = JEnv->GetFieldID(RectClass, "bottom", "I");
	JEnv->DeleteLocalRef(RectClass);

	// Set up the initial decoder information.
	SetupDecoderInformation();
}


//-----------------------------------------------------------------------------
/**
 * DTOR
 */
FElectraVideoDecoderCommonAndroidJava::~FElectraVideoDecoderCommonAndroidJava()
{
	FScopeLock lock(&Lock);
	release();

	JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
	JEnv->DeleteGlobalRef(FCreateParametersClass);
	JEnv->DeleteGlobalRef(FDecoderInformationClass);
	JEnv->DeleteGlobalRef(FOutputBufferInfoClass);
	JEnv->DeleteGlobalRef(FOutputFormatInfoClass);

	CurrentDecoderInformation.Reset();
}


//-----------------------------------------------------------------------------
/**
 * Sets up the current decoder information.
 */
void FElectraVideoDecoderCommonAndroidJava::SetupDecoderInformation()
{
	// Create an instance of the init param structure and fill in the members.
	JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
	jobject OutputInfo = JEnv->CallObjectMethod(Object, GetDecoderInformationFN.Method);
	GClearException(JEnv);
	// Failure will return no object.
	check(OutputInfo != nullptr);
	if (OutputInfo != nullptr)
	{
		CurrentDecoderInformation = MakeUnique<FDecoderInformation>();
		CurrentDecoderInformation->ApiLevel = JEnv->GetIntField(OutputInfo, FDecoderInformation_ApiLevel);
		CurrentDecoderInformation->bIsAdaptive = JEnv->GetBooleanField(OutputInfo, FDecoderInformation_bIsAdaptive);
		CurrentDecoderInformation->bCanUse_SetOutputSurface = JEnv->GetBooleanField(OutputInfo, FDecoderInformation_bCanUse_SetOutputSurface);
		JEnv->DeleteLocalRef(OutputInfo);
	}
}


//-----------------------------------------------------------------------------
/**
 * Creates a Java instance of a video decoder for the given codec.
 *
 * @param InCodec The video codec to create a decoder for.
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::CreateDecoder(EElectraAndroidVideoCodec InCodec, bool bCpuYuvOutput)
{
	FScopeLock lock(&Lock);
	int32 result = -1;

	check(!bHaveDecoder);

	CurrentDecoderInformation.Reset();

#if !UE_BUILD_SHIPPING
	CpuYuvFailureTest = bCpuYuvOutput ? CVarElectraAndroidCpuYuvFailureTest.GetValueOnAnyThread() : 0;
#endif

	// Create and initialize a decoder instance.
	result = CallMethodNoVerify<int>(CreateDecoderFN, (jint)InCodec, bCpuYuvOutput, (jint)CpuYuvFailureTest);
	GClearException();
	if (result != 0)
	{
		return 1;
	}

	// Get decoder information
	SetupDecoderInformation();

	bUseCpuYuvOutput = bCpuYuvOutput;
	if (bUseCpuYuvOutput)
	{
		PendingOutputBuffers = 0;
		OutputError.Reset();
	}
	bHaveDecoder = true;
	return 0;
}

//-----------------------------------------------------------------------------
/**
 * Initializes the video decoder instance.
 *
 * @param InCreateParams
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::InitializeDecoder(const FCreateParameters& InCreateParams)
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		int32 result = -1;

		// Create an instance of the init param structure and fill in the members.
		JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
		jobject CreateParams = JEnv->NewObject(FCreateParametersClass, FCreateParametersCTOR);
		JEnv->SetIntField(CreateParams, FCreateParameters_MaxWidth, InCreateParams.MaxWidth);
		JEnv->SetIntField(CreateParams, FCreateParameters_MaxHeight, InCreateParams.MaxHeight);
		JEnv->SetIntField(CreateParams, FCreateParameters_MaxFPS, InCreateParams.MaxFrameRate);
		//JEnv->SetBooleanField(CreateParams, FCreateParameters_bNeedSecure, false);
		//JEnv->SetBooleanField(CreateParams, FCreateParameters_bNeedTunneling, false);
		JEnv->SetIntField(CreateParams, FCreateParameters_NativeDecoderID, InCreateParams.NativeDecoderID);
		JEnv->SetIntField(CreateParams, FCreateParameters_Width, InCreateParams.Width);
		JEnv->SetIntField(CreateParams, FCreateParameters_Height, InCreateParams.Height);

		// The codec specific data has already been brought into the layout MediaCodec expects by the
		// decoder that created us, so we only have to hand it over as-is.
		if (!InCreateParams.CSD0.IsEmpty())
		{
			jbyteArray CSD0 = MakeJavaByteArray(InCreateParams.CSD0.GetData(), InCreateParams.CSD0.Num());
			JEnv->SetObjectField(CreateParams, FCreateParameters_CSD0, CSD0);
			JEnv->DeleteLocalRef(CSD0);
			// CSD1 is only used by some codecs (H.264 puts the PPS there) and only in addition to CSD0.
			if (!InCreateParams.CSD1.IsEmpty())
			{
				jbyteArray CSD1 = MakeJavaByteArray(InCreateParams.CSD1.GetData(), InCreateParams.CSD1.Num());
				JEnv->SetObjectField(CreateParams, FCreateParameters_CSD1, CSD1);
				JEnv->DeleteLocalRef(CSD1);
			}
		}

		// Pass along decoder output surface. This is a global ref that we take control over now.
		jobject GlobalSurfaceRef = InCreateParams.VideoCodecSurface;
		if (GlobalSurfaceRef)
		{
			JEnv->SetObjectField(CreateParams, FCreateParameters_VideoCodecSurface, GlobalSurfaceRef);
		}
		JEnv->SetBooleanField(CreateParams, FCreateParameters_bSurfaceIsView, InCreateParams.bSurfaceIsView);

		// Create and initialize a decoder instance.
		result = CallMethodNoVerify<int>(ConfigureDecoderFN, CreateParams);
		JEnv->DeleteLocalRef(CreateParams);
		// We now release the global ref of the surface we were given. The decoder should have taken ownership of it now.
		if (GlobalSurfaceRef)
		{
			JEnv->DeleteGlobalRef(GlobalSurfaceRef);
		}

		GClearException(JEnv);
		if (result != 0)
		{
			return 1;
		}

		return 0;
	}
	else
	{
		return 1;
	}
}


//-----------------------------------------------------------------------------
/**
 * Attempts to set a new output surface on an existing and configured decoder.
 *
 * @param InNewOutputSurface
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::SetOutputSurface(jobject InNewOutputSurface)
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		int32 result = -1;
		result = CallMethodNoVerify<int>(SetOutputSurfaceFN, InNewOutputSurface);
		GClearException();
		if (result != 0)
		{
			return 1;
		}
		return 0;
	}
	else
	{
		return 1;
	}
}


//-----------------------------------------------------------------------------
/**
 * Releases (destroys) the Java video decoder instance.
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::ReleaseDecoder()
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		if (bUseCpuYuvOutput)
		{
			++CurrentValidCount;
			PendingOutputBuffers = 0;
		}
		int32 result = CallMethodNoVerify<int>(ReleaseDecoderFN);
		GClearException();
		bHaveDecoder = false;
		return result ? 1 : 0;
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Releases (destroys) the Java texture renderer the Java decoder has created
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::release()
{
	Stop();

	int32 result = CallMethodNoVerify<int>(ReleaseFN);
	GClearException();
	return result ? 1 : 0;
}


//-----------------------------------------------------------------------------
/**
 * Returns decoder information.
 *
 * @return Pointer to decoder information or null when no decoder has been created.
 */
const IElectraVideoDecoderCommonAndroidJava::FDecoderInformation* FElectraVideoDecoderCommonAndroidJava::GetDecoderInformation()
{
	return CurrentDecoderInformation.Get();
}


//-----------------------------------------------------------------------------
/**
 * Starts the decoder instance.
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::Start()
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder && !bIsStarted)
	{
		int32 result = CallMethodNoVerify<int>(StartFN);
		GClearException();
		if (result)
		{
			return result;
		}
		bIsStarted = true;
		return 0;
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Stops the decoder instance.
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::Stop()
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder && bIsStarted)
	{
		if (bUseCpuYuvOutput)
		{
			++CurrentValidCount;
			PendingOutputBuffers = 0;
		}
		int32 result = CallMethodNoVerify<int>(StopFN);
		GClearException();
		if (result)
		{
			return result;
		}
		bIsStarted = false;
		return 0;
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Flushes the decoder instance.
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::Flush()
{
	FScopeLock lock(&Lock);

	// Need to increment the valid count to ensure we will not try to release or render output buffers
	// that have become invalid.
	++CurrentValidCount;
	if (bUseCpuYuvOutput)
	{
		PendingOutputBuffers = 0;
		OutputError.Reset();
	}

	// Synchronously operating decoders must be in the started state to be flushed.
	if (bHaveDecoder && bIsStarted)
	{
		int32 result = CallMethodNoVerify<int>(FlushFN);
		GClearException();
		return result;
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Resets the decoder instance.
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::Reset()
{
	FScopeLock lock(&Lock);
	// Synchronously operating decoders should (must?) be in the stopped state to be reset.
	if (bHaveDecoder && !bIsStarted)
	{
		if (bUseCpuYuvOutput)
		{
			++CurrentValidCount;
			PendingOutputBuffers = 0;
		}
		int32 result = CallMethodNoVerify<int>(ResetFN);
		GClearException();
		return result ? 1 : 0;
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Dequeues an input buffer.
 *
 * @param InTimeoutUsec Timeout in microseconds to wait for an available buffer.
 *
 * @return >= 0 returns the index of the successfully dequeued buffer, negative values indicate an error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::DequeueInputBuffer(int32 InTimeoutUsec)
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		int32 result = CallMethodNoVerify<int>(DequeueInputBufferFN, InTimeoutUsec);
		GClearException();
		return result;
	}
	return -1;
}


//-----------------------------------------------------------------------------
/**
 * Queues input for decoding in the buffer with a previously dequeued (calling DequeueInputBuffer()) index.
 *
 * @param InBufferIndex Index of the buffer to put data into and enqueue for decoding (see DequeueInputBuffer()).
 * @param InPrefixData Data to prefix the data to decode with. If given it is usually the SPS & PPS.
 * @param InPrefixSize Size of the prefix data.
 * @param InAccessUnitData Data to be decoded.
 * @param InAccessUnitSize Size of the data to be decoded.
 * @param InTimestampUSec Timestamp (PTS) of the data, in microseconds.
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::QueueInputBuffer(int32 InBufferIndex, const void* InPrefixData, int32 InPrefixSize, const void* InAccessUnitData, int32 InAccessUnitSize, int64 InTimestampUSec)
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		int32 result;
		JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
		if (InPrefixData && InPrefixSize)
		{
			uint8* Temp = (uint8*)FMemory::Malloc(InPrefixSize + InAccessUnitSize);
			FMemory::Memcpy(Temp, InPrefixData, InPrefixSize);
			FMemory::Memcpy(Temp+InPrefixSize, InAccessUnitData, InAccessUnitSize);
			jbyteArray InData = MakeJavaByteArray((const uint8*)Temp, InPrefixSize + InAccessUnitSize);
			result = CallMethodNoVerify<int>(QueueInputBufferFN, InBufferIndex, (jlong)InTimestampUSec, InData);
			JEnv->DeleteLocalRef(InData);
			FMemory::Free(Temp);
		}
		else
		{
			jbyteArray InData = MakeJavaByteArray((const uint8*)InAccessUnitData, InAccessUnitSize);
			result = CallMethodNoVerify<int>(QueueInputBufferFN, InBufferIndex, (jlong)InTimestampUSec, InData);
			JEnv->DeleteLocalRef(InData);
		}
		GClearException(JEnv);
		return result ? 1 : 0;
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Queues codec specific data for the following to-be-decoded data buffers.
 *
 * @param InBufferIndex Index of the buffer to put data into and enqueue for decoding (see DequeueInputBuffer()).
 * @param InCSDData Codec specific data
 * @param InCSDSize Size of the codec specific data
 * @param InTimestampUSec Timestamp (PTS) of the data, in microseconds. Must be the same as the next data to be decoded.
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::QueueCSDInputBuffer(int32 InBufferIndex, const void* InCSDData, int32 InCSDSize, int64 InTimestampUSec)
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
		jbyteArray  InData = MakeJavaByteArray((const uint8*)InCSDData, InCSDSize);
		int32 result = CallMethodNoVerify<int>(QueueCSDInputBufferFN, InBufferIndex, (jlong)InTimestampUSec, InData);
		JEnv->DeleteLocalRef(InData);
		GClearException(JEnv);
		return result ? 1 : 0;
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Queues end of stream for the buffer with a previously dequeued (calling DequeueInputBuffer()) index.
 *
 * @param InBufferIndex Index of the buffer to put the EOS flag into and enqueue for decoding (see DequeueInputBuffer()).
 * @param InTimestampUSec Timestamp the previous data had. Can be 0.
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::QueueEOSInputBuffer(int32 InBufferIndex, int64 InTimestampUSec)
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		int32 result = CallMethodNoVerify<int>(QueueEOSInputBufferFN, InBufferIndex, (jlong)InTimestampUSec);
		GClearException();
		return result ? 1 : 0;
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Returns format information of the decoded samples.
 *
 * @param OutFormatInfo
 * @param InOutputBufferIndex RESERVED FOR NOW - Pass any negative value to get the output format after DequeueOutputBuffer() returns a BufferIndex of MediaCodec_INFO_OUTPUT_FORMAT_CHANGED.
 *
 * @return 0 if successful, 1 on error.
 */
int32 FElectraVideoDecoderCommonAndroidJava::GetOutputFormatInfo(FOutputFormatInfo& OutFormatInfo, int32 InOutputBufferIndex)
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
		jobject OutputInfo = JEnv->CallObjectMethod(Object, GetOutputFormatInfoFN.Method, InOutputBufferIndex);
		GClearException(JEnv);
		// Failure will return no object.
		if (OutputInfo != nullptr)
		{
			OutFormatInfo.Width = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_Width);
			OutFormatInfo.Height = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_Height);
			OutFormatInfo.CropTop = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_CropTop);
			OutFormatInfo.CropBottom = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_CropBottom);
			OutFormatInfo.CropLeft = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_CropLeft);
			OutFormatInfo.CropRight = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_CropRight);
			OutFormatInfo.Stride = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_Stride);
			OutFormatInfo.SliceHeight = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_SliceHeight);
			OutFormatInfo.ColorFormat = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_ColorFormat);
			OutFormatInfo.ColorTransfer = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_ColorTransfer);
			OutFormatInfo.ColorRange = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_ColorRange);
			OutFormatInfo.ColorStandard = JEnv->GetIntField(OutputInfo, FOutputFormatInfo_ColorStandard);
			JEnv->DeleteLocalRef(OutputInfo);
			return 0;
		}
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Dequeues an output buffer.
 *
 * @param InTimeoutUsec Timeout in microseconds to wait for an available buffer.
 *
 * @return 0 on success, 1 on failure. The OutBufferInfo.BufferIndex indicates the buffer index.
 */
int32 FElectraVideoDecoderCommonAndroidJava::DequeueOutputBuffer(FOutputBufferInfo& OutBufferInfo, int32 InTimeoutUsec)
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
		jobject OutputInfo = JEnv->CallObjectMethod(Object, DequeueOutputBufferFN.Method, InTimeoutUsec);
		GClearException(JEnv);
		// Failure will return no object.
		if (OutputInfo != nullptr)
		{
			OutBufferInfo.ValidCount = CurrentValidCount;
			OutBufferInfo.BufferIndex = JEnv->GetIntField(OutputInfo, FOutputBufferInfo_BufferIndex);
			OutBufferInfo.PresentationTimestamp = JEnv->GetLongField(OutputInfo, FOutputBufferInfo_PresentationTimestamp);
			OutBufferInfo.Size = JEnv->GetIntField(OutputInfo, FOutputBufferInfo_Size);
			OutBufferInfo.bIsEOS = JEnv->GetBooleanField(OutputInfo, FOutputBufferInfo_bIsEOS);
			OutBufferInfo.bIsConfig = JEnv->GetBooleanField(OutputInfo, FOutputBufferInfo_bIsConfig);
			JEnv->DeleteLocalRef(OutputInfo);
			return 0;
		}
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Returns the decoded samples from a decoder output buffer in the decoder native format!
 *
 * @param OutBufferDataPtr
 * @param OutBufferDataSize
 * @param InOutBufferInfo
 *
 * @return 0 on success, 1 on failure.
 */
int32 FElectraVideoDecoderCommonAndroidJava::GetOutputBuffer(void*& OutBufferDataPtr, int32 OutBufferDataSize, const FOutputBufferInfo& InOutBufferInfo)
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		if (InOutBufferInfo.ValidCount == CurrentValidCount)
		{
			JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
			jbyteArray RawDecoderArray = (jbyteArray)JEnv->CallObjectMethod(Object, GetOutputBufferFN.Method, InOutBufferInfo.BufferIndex);
			GClearException(JEnv);

			if (RawDecoderArray != nullptr && OutBufferDataPtr != nullptr)
			{
				jbyte* RawDataPtr = JEnv->GetByteArrayElements(RawDecoderArray, 0);
				int32 RawBufferSize = JEnv->GetArrayLength(RawDecoderArray);

				check(RawBufferSize == InOutBufferInfo.Size);
				check(RawBufferSize <= OutBufferDataSize)
				if (RawDataPtr != nullptr)
				{
					FMemory::Memcpy(OutBufferDataPtr, RawDataPtr, RawBufferSize <= OutBufferDataSize ? RawBufferSize : OutBufferDataSize);
					JEnv->ReleaseByteArrayElements(RawDecoderArray, RawDataPtr, JNI_ABORT);
				}
			}
			if (RawDecoderArray != nullptr)
			{
				JEnv->DeleteLocalRef(RawDecoderArray);
			}
			return 0;
		}
		else
		{
			// Decoder got flushed, buffer index no longer valid.
			return 1;
		}
	}
	return 1;
}


//-----------------------------------------------------------------------------
/**
 * Releases the decoder output buffer back to the decoder.
 *
 * @param BufferIndex
 * @param ValidCount
 * @param bRender
 * @param releaseAt
 *
 * @return 0 on success, 1 on failure.
 */
int32 FElectraVideoDecoderCommonAndroidJava::ReleaseOutputBuffer(int32 BufferIndex, int32 ValidCount, bool bRender, int64 releaseAt)
{
	FScopeLock lock(&Lock);
	if (bHaveDecoder)
	{
		// Still same decoder instance?
		if (ValidCount == CurrentValidCount)
		{
			// Yes...
			int32 result = CallMethodNoVerify<int>(ReleaseOutputBufferFN, BufferIndex, bRender, releaseAt);
			GClearException();
			return result ? 1 : 0;
		}
		else
		{
			// Decoder got flushed, buffer index no longer valid.
			// This is NOT an error!
			return 0;
		}
	}
	return 1;

}


#endif

#endif
