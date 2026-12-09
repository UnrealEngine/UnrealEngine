// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "common_video/VideoDecoderCapabilities_Android.h"

#include "ElectraDecodersModule.h"

#if PLATFORM_ANDROID
#include "HAL/Platform.h"

#if (defined(USE_ANDROID_JNI_WITHOUT_GAMEACTIVITY) && USE_ANDROID_JNI_WITHOUT_GAMEACTIVITY != 0) || USE_ANDROID_JNI
#include "Android/AndroidPlatform.h"
#include "Android/AndroidJava.h"

namespace ElectraAndroidVideoCodecCapabilities
{
	static bool bHaveQueried = false;
	static TArray<FElectraAndroidVideoCodecCapabilities> Capabilities;


	static void ClearException(JNIEnv* InEnv)
	{
		if (InEnv && InEnv->ExceptionCheck())
		{
			InEnv->ExceptionDescribe();
			InEnv->ExceptionClear();
		}
	}

	static FString GetStringField(JNIEnv* InEnv, jobject InObject, jfieldID InField)
	{
		FString Result;
		if (InField)
		{
			jstring String = static_cast<jstring>(InEnv->GetObjectField(InObject, InField));
			if (String)
			{
				const char* Chars = InEnv->GetStringUTFChars(String, nullptr);
				if (Chars)
				{
					Result = FString(UTF8_TO_TCHAR(Chars));
					InEnv->ReleaseStringUTFChars(String, Chars);
				}
				InEnv->DeleteLocalRef(String);
			}
		}
		return Result;
	}

	static void GetIntArrayField(JNIEnv* InEnv, jobject InObject, jfieldID InField, TArray<int32>& OutValues)
	{
		OutValues.Empty();
		if (InField)
		{
			jintArray Array = static_cast<jintArray>(InEnv->GetObjectField(InObject, InField));
			if (Array)
			{
				const jsize Num = InEnv->GetArrayLength(Array);
				if (Num > 0)
				{
					OutValues.SetNumUninitialized(Num);
					InEnv->GetIntArrayRegion(Array, 0, Num, reinterpret_cast<jint*>(OutValues.GetData()));
				}
				InEnv->DeleteLocalRef(Array);
			}
		}
	}


	/**
	 * Pulls one FCodecCapabilities object across to our own struct.
	 * Returns false when the object is not what we expect it to be, in which case nothing that
	 * was read from it can be trusted.
	 */
	static bool GetCapabilitiesFromJava(JNIEnv* InEnv, jclass InClass, jobject InObject, FElectraAndroidVideoCodecCapabilities& OutCaps)
	{
		// Whether a codec is available is the one thing we must be able to read. Getting a false
		// out of a field that is not there would have us claim that nothing can be decoded at all.
		jfieldID AvailableField = InEnv->GetFieldID(InClass, "bIsAvailable", "Z");
		ClearException(InEnv);
		if (!AvailableField)
		{
			return false;
		}

		auto GetBool = [&](const char* InName) -> bool
		{
			jfieldID Field = InEnv->GetFieldID(InClass, InName, "Z");
			ClearException(InEnv);
			return Field ? InEnv->GetBooleanField(InObject, Field) != 0 : false;
		};
		auto GetInt = [&](const char* InName, int32 InDefault) -> int32
		{
			jfieldID Field = InEnv->GetFieldID(InClass, InName, "I");
			ClearException(InEnv);
			return Field ? (int32)InEnv->GetIntField(InObject, Field) : InDefault;
		};
		auto GetLong = [&](const char* InName) -> int64
		{
			jfieldID Field = InEnv->GetFieldID(InClass, InName, "J");
			ClearException(InEnv);
			return Field ? (int64)InEnv->GetLongField(InObject, Field) : 0;
		};
		auto GetString = [&](const char* InName) -> FString
		{
			jfieldID Field = InEnv->GetFieldID(InClass, InName, "Ljava/lang/String;");
			ClearException(InEnv);
			return GetStringField(InEnv, InObject, Field);
		};
		auto GetIntArray = [&](const char* InName, TArray<int32>& OutValues) -> void
		{
			jfieldID Field = InEnv->GetFieldID(InClass, InName, "[I");
			ClearException(InEnv);
			GetIntArrayField(InEnv, InObject, Field, OutValues);
		};

		OutCaps.bIsAvailable = InEnv->GetBooleanField(InObject, AvailableField) != 0;
		OutCaps.bIsAdaptive = GetBool("bIsAdaptive");
		OutCaps.bIsSecure = GetBool("bIsSecure");
		OutCaps.bIsSoftwareOnly = GetBool("bIsSoftwareOnly");
		OutCaps.DecoderName = GetString("DecoderName");
		OutCaps.MinWidth = GetInt("MinWidth", 0);
		OutCaps.MaxWidth = GetInt("MaxWidth", 0);
		OutCaps.MinHeight = GetInt("MinHeight", 0);
		OutCaps.MaxHeight = GetInt("MaxHeight", 0);
		OutCaps.WidthAlignment = GetInt("WidthAlignment", 1);
		OutCaps.HeightAlignment = GetInt("HeightAlignment", 1);
		OutCaps.MaxFrameRate = GetInt("MaxFrameRate", 0);
		OutCaps.MaxPixelsPerSecond = GetLong("MaxPixelsPerSecond");

		TArray<int32> Profiles, Levels, Tiers, BitDepths;
		GetIntArray("Profiles", Profiles);
		GetIntArray("Levels", Levels);
		GetIntArray("Tiers", Tiers);
		GetIntArray("BitDepths", BitDepths);
		// These are parallel arrays and must be of equal length. If they are not then something
		// is off and we rather have no profile information at all than a wrong one.
		if (Profiles.Num() == Levels.Num() && Profiles.Num() == Tiers.Num() && Profiles.Num() == BitDepths.Num())
		{
			OutCaps.ProfileLevels.Reserve(Profiles.Num());
			for(int32 i=0; i<Profiles.Num(); ++i)
			{
				FElectraAndroidVideoCodecCapabilities::FProfileLevel& pl = OutCaps.ProfileLevels.Emplace_GetRef();
				pl.Profile = Profiles[i];
				pl.Level = Levels[i];
				pl.Tier = Tiers[i];
				pl.BitDepth = BitDepths[i];
			}
		}
		ClearException(InEnv);
		return true;
	}


	static void QueryDevice()
	{
		JNIEnv* JEnv = AndroidJavaEnv::GetJavaEnv();
		if (!JEnv)
		{
			UE_LOGF(LogElectraDecoders, Log, "Android video decoder capabilities: no Java environment");
			return;
		}

		jclass Class = AndroidJavaEnv::FindJavaClass("com/epicgames/unreal/ElectraDecoderVideoCapabilities");
		ClearException(JEnv);
		jclass CapsClass = AndroidJavaEnv::FindJavaClass("com/epicgames/unreal/ElectraDecoderVideoCapabilities$FCodecCapabilities");
		ClearException(JEnv);
		if (!Class || !CapsClass)
		{
			UE_LOGF(LogElectraDecoders, Warning, "Android video decoder capabilities: could not find the Java helper class");
			if (CapsClass)
			{
				JEnv->DeleteLocalRef(CapsClass);
			}
			if (Class)
			{
				JEnv->DeleteLocalRef(Class);
			}
			return;
		}

		jmethodID Method = JEnv->GetStaticMethodID(Class, "GetAllCapabilities", "()[Lcom/epicgames/unreal/ElectraDecoderVideoCapabilities$FCodecCapabilities;");
		ClearException(JEnv);
		if (Method)
		{
			jobjectArray All = static_cast<jobjectArray>(JEnv->CallStaticObjectMethod(Class, Method));
			ClearException(JEnv);
			if (All)
			{
				const int32 kMaxCodecs = 64;
				const int32 Num = FMath::Min((int32)JEnv->GetArrayLength(All), kMaxCodecs);
				Capabilities.SetNum(Num);
				for(int32 i=0; i<Num; ++i)
				{
					jobject One = JEnv->GetObjectArrayElement(All, i);
					ClearException(JEnv);
					if (One)
					{
						const bool bOk = GetCapabilitiesFromJava(JEnv, CapsClass, One, Capabilities[i]);
						JEnv->DeleteLocalRef(One);
						if (!bOk)
						{
							// The Java class is not what we built against. Rather than going by
							// something we misread we forget all of it and use the defaults.
							UE_LOGF(LogElectraDecoders, Warning, "Android video decoder capabilities: unexpected Java capability class");
							Capabilities.Empty();
							break;
						}
					}
				}
				JEnv->DeleteLocalRef(All);
			}
		}

		JEnv->DeleteLocalRef(CapsClass);
		JEnv->DeleteLocalRef(Class);
	}


	void Startup()
	{
		if (bHaveQueried)
		{
			return;
		}
		bHaveQueried = true;

		QueryDevice();

		if (Capabilities.IsEmpty())
		{
			UE_LOGF(LogElectraDecoders, Log, "Android video decoder capabilities are not known");
			return;
		}

		// Log what we found. This is the kind of thing we will want to see in a device report.
		for(int32 i=0; i<Capabilities.Num(); ++i)
		{
			const FElectraAndroidVideoCodecCapabilities& Caps = Capabilities[i];
			if (!Caps.bIsAvailable)
			{
				continue;
			}
			FString ProfileLevels;
			for(int32 j=0; j<Caps.ProfileLevels.Num(); ++j)
			{
				ProfileLevels += FString::Printf(TEXT("%s%d@%d"), j ? TEXT(", ") : TEXT(""), Caps.ProfileLevels[j].Profile, Caps.ProfileLevels[j].Level);
				if (Caps.ProfileLevels[j].Tier)
				{
					ProfileLevels += TEXT("(high tier)");
				}
				if (Caps.ProfileLevels[j].BitDepth)
				{
					ProfileLevels += FString::Printf(TEXT("(%d bit)"), Caps.ProfileLevels[j].BitDepth);
				}
			}
			UE_LOGF(LogElectraDecoders, Log, "Android video decoder \"%ls\": %dx%d - %dx%d, %d fps, %lld pixels/s, %s%sprofiles [%ls]",
				*Caps.DecoderName,
				Caps.MinWidth, Caps.MinHeight, Caps.MaxWidth, Caps.MaxHeight,
				Caps.MaxFrameRate, (long long)Caps.MaxPixelsPerSecond,
				Caps.bIsSoftwareOnly ? "software, " : "",
				Caps.bIsAdaptive ? "adaptive, " : "",
				*ProfileLevels);
		}
	}

	void Shutdown()
	{
		Capabilities.Empty();
		bHaveQueried = false;
	}

	bool Get(const FElectraAndroidVideoCodecCapabilities*& OutCapabilities, EElectraAndroidVideoCodec InCodec)
	{
		OutCapabilities = nullptr;
		// The Java side always hands back one entry per codec, so getting anything
		// at all means the enumeration ran.
		if (Capabilities.IsEmpty())
		{
			return false;
		}
		const int32 Index = (int32)InCodec;
		if (Index > 0 && Index < Capabilities.Num() && Capabilities[Index].bIsAvailable)
		{
			OutCapabilities = &Capabilities[Index];
		}
		return true;
	}

} // namespace ElectraAndroidVideoCodecCapabilities

#else // no JNI

namespace ElectraAndroidVideoCodecCapabilities
{
	void Startup()
	{ }
	void Shutdown()
	{ }
	bool Get(const FElectraAndroidVideoCodecCapabilities*& OutCapabilities, EElectraAndroidVideoCodec InCodec)
	{ OutCapabilities = nullptr; return false; }
}

#endif // JNI

#endif // PLATFORM_ANDROID
