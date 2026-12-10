// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

public class Launch_Android : Launch
{
	protected override bool bAllowRenderStepsWithoutEngine => true;

	public Launch_Android(ReadOnlyTargetRules Target) : base(Target)
	{
		if (!Target.bCompileAgainstEngine)
		{
			PrivateDependencyModuleNames.Add("InputCore");

			// The GPU and texture format queries of the platform layer are implemented in OpenGLDrv
			PrivateDependencyModuleNames.Add("OpenGLDrv");

			// GameActivity.java needs the permission library that the AndroidPermission plugin packages
			string PermissionPluginPath = Utils.MakePathRelativeTo(Path.Combine(EngineDirectory, "Plugins/Runtime/AndroidPermission/Source/AndroidPermission"), Target.RelativeEnginePath);
			AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(PermissionPluginPath, "AndroidPermission_APL.xml"));
		}
	}
}
