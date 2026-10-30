TPS
"<?xml version=""1.0"" encoding=""utf-8""?>
<TpsData xmlns:xsd=""http://www.w3.org/2001/XMLSchema"" xmlns:xsi=""http://www.w3.org/2001/XMLSchema-instance"">
  <Name>Android NDK native_app_glue (The Android Open Source Project)</Name>
  <!-- Software Name and Version  -->
<!-- Software Name: Android NDK native_app_glue (The Android Open Source Project)
    Download Link: https://android.googlesource.com/platform/ndk/+/refs/tags/ndk-r27c/sources/android/native_app_glue/
    Version: r27c (NDK 27.2.12479018)
    Notes: Upstream NOTICE: https://android.googlesource.com/platform/ndk/+/refs/tags/ndk-r27c/sources/android/native_app_glue/NOTICE (""Copyright (C) 2010 The Android Open Source Project"", Apache 2.0). The depot already has the AOSP Apache 2.0 license text at /Engine/Source/ThirdParty/Licenses/AndroidOpenSourceProject_License.txt, used by the existing AOSP TPS        
    (/Engine/Source/Runtime/Core/Private/Android/AndroidOpenSourceProject.tps)
        -->
<Location>/Engine/Source/Runtime/Launch/Private/Android/</Location>
<Function>Glue between Android's NativeActivity (UI-thread lifecycle, window and input-queue callbacks) and the application's native main thread: it runs android_main on its own thread and passes lifecycle, window and input events to the engine through a command queue.</Function>
<Eula>https://www.apache.org/licenses/LICENSE-2.0</Eula>
  <RedistributeTo>
<EndUserGroup></EndUserGroup>
    <EndUserGroup>P4</EndUserGroup>
    <EndUserGroup>Git</EndUserGroup>
  </RedistributeTo>
  <LicenseFolder>/Engine/Source/ThirdParty/Licenses</LicenseFolder>
</TpsData>
 "
