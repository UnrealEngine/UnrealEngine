// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WebTestsServerCpp : ModuleRules
{
	public WebTestsServerCpp(ReadOnlyTargetRules Target) : base(Target)
	{
		bUseUnity = false;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"ApplicationCore",
				"MainLoop",
				"Projects",
				"HTTPServer",
				"WebSocketServer",
				"Sockets",
				"Json",
			});

		// The TLS test proxy (WebTestsTlsProxy.cpp) and its certificate generation (WebTestsTlsCerts.cpp)
		// call OpenSSL directly. The SSL include path is only for SslIncludes.h, which includes the OpenSSL
		// headers in the right order; nothing links against the SSL module itself.
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
		PrivateIncludePathModuleNames.Add("SSL");
	}
}
