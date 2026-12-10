// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Text;
using System.Xml;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/* UnrealPluginLanguage (UPL) is a simple XML-based language for manipulating XML and returning
	 * strings.  It contains an <init> section which is evaluated once per architecture before any
	 * other sections.  The state is maintained and carried forward to the next section evaluated
	 * so the order the sections are executed matters.
	 * 
	 * While UPL is a general system for modifying and quering XML it is specifically used to allow
	 * plug-ins to affect the global configuration of the package that they are a part of. For
	 * example, this allows a plug-in to modify an Android's APK AndroidManfiest.xml file or an
	 * IOS IPA's plist file. UBT will also query a plug-in's UPL xml file for strings to be included
	 * in files that must be common to the package such as some .java files on Android.
	 * 
	 * If you need to see the instructions executed in your plugin context add the following to
	 * enable tracing:
	 * 
	 *	<trace enable="true"/>
	 *	
	 * After this instruction all the nodes actually executed in your context will be written to the
	 * log until you do a <trace enable="false"/>.  You can also get a dump of all the variables in
	 * your context with this command:
	 * 
	 *	<dumpvars/>
	 * 
	 * Bool, Int, and String variable types are supported.  Any attribute may reference a variable
	 * and will be replaced with the string equivalent before evaluation using this syntax:
	 * 
	 *	$B(name) = boolean variable "name"'s value
	 *	$I(name) = integer variable "name"'s value
	 *	$S(name) = string variable "name"'s value
	 *	$E(name) = element variable "name"'s value
	 * 
	 * The following variables are initialized automatically:
	 * 
	 *	$S(Output) = the output returned for evaluating the section (initialized to Input)
	 *	$S(UnrealArch) = target Unreal arch (arm32, arm64, x86, x64)
	 *	$S(Architecture) = target architecture (armeabi-armv7a, arm64-v8a, x86, x86_64)
	 *	$S(PluginDir) = directory the XML file was loaded from
	 *	$S(EngineDir) = engine directory
	 *	$S(BuildDir) = project's platform appropriate build directory (within the Intermediate folder)
	 *	$S(Configuration) = configuration type (Debug, DebugGame, Development, Test, Shipping)
	 *	$B(Distribution) = true if distribution build
	 *	$B(IsEmbedded) = true if project compiled for embedded use [Android-only]
	 *	$I(EngineMajorVersion) = major version of engine (ex. 4)
	 *	$I(EngineMinorVersion) = minor version of engine (ex. 21)
	 *	$I(EnginePatchVersion) = patch version of engine (ex. 0)
	 *	$S(EngineVersion) = engine version string (ex. "4.21.0")
	 * 
	 * Note: with the exception of the above variables, all are in the context of the plugin to
	 * prevent namespace collision; trying to set a new value to any of the above, with the
	 * exception of Output, will only affect the current context.
	 * 
	 * The following nodes allow manipulation of variables:
	 * 
	 *	<setBool result="" value=""/>
	 *	<setInt result="" value=""/>
	 *	<setString result="" value=""/>
	 *	<setElement result="" value=""/>
	 *	<setElement result="" value="" text=""/>
	 *	<setElement result="" xml=""/>
	 *	
	 * <setElement> with value creates an empty XML element with the tag set to value.
	 * <setElement> with value and text creates an XML element with tag set to value of unparsed text.
	 * <setElement> with xml will parse the XML provided.  Remember to escape any special characters!
	 * 
	 * Variables may also be set from a property in an ini file:
	 * 
	 *	<setBoolFromProperty result="" ini="" section="" property="" default=""/>
	 *	<setBoolFromPropertyContains result="" ini="" section="" property="" default="" contains=""/>
	 *	<setIntFromProperty result="" ini="" section="" property="" default=""/>
	 *	<setIntFromPropertyArrayNum result="" ini="" section="" property=""/>
	 *	<setStringFromProperty result="" ini="" section="" property="" default=""/>
	 *	<setStringFromPropertyArray result="" ini="" section="" property="" index="" default=""/>
     *	
     * Strings may also be set from an environment variable using the <setStringFromEnvVar> node.
	 * The environment variable must be specified as the 'value' attribute and wrapped in a pair
	 * of '%' characters.
     *	
     *	<setStringFromEnvVar result="" value=""/>
	 *	
	 * You can also check if a specific environment variable is defined (again, wrapped in '%' characters):
	 * 
	 *  <setBoolEnvVarDefined result="" value=""/>
	 *  
	 * A general example for using environment variable nodes:
	 * 
	 *  <setBoolEnvVarDefined result="bHasNDK" value="%NDKROOT%"/>
	 *  <setStringFromEnvVar result="NDKPath" value="%NDKROOT%"/>
	 * 
	 * Boolean variables may also be set to the result of applying operators:
	 * 
	 *	<setBoolNot result="" source=""/>
	 *	<setBoolAnd result="" arg1="" arg2=""/>
	 *	<setBoolOr result="" arg1="" arg2=""/>
	 *	<setBoolIsEqual result="" arg1="" arg2=""/>
	 *	<setBoolIsLess result="" arg1="" arg2=""/>
	 *	<setBoolIsLessEqual result="" arg1="" arg2=""/>
	 *	<setBoolIsGreater result="" arg1="" arg2=""/>
	 *	<setBoolIsGreaterEqual result="" arg1="" arg2=""/>
	 *	<setBoolFromPropertyContains result="" ini="" section="" property="" contains=""/>
	 * 
	 * Integer variables may use these arithmetic operations: 
	 * 
	 *	<setIntAdd result="" arg1="" arg2=""/>
	 *	<setIntSubtract result="" arg1="" arg2=""/>
	 *	<setIntMultiply result="" arg1="" arg2=""/>
	 *	<setIntDivide result="" arg1="" arg2=""/>
	 * 
	 * Strings are manipulated with the following:
	 * 
 	 *	<setStringAdd result="" arg1="" arg2=""/>
	 *	<setStringSubstring result="" source="" start="" length=""/>
	 *	<setStringSubstringAfterFind result="" source="" find="" length="" default=""/>
	 *	<setStringReplace result="" source="" find="" with=""/>
	 *	<setStringToLower result="" source=""/>
	 *	<setStringToUpper result="" source=""/>
	 *	
	 * <setStringSubstringAfterFind> is equivalent to calling setStringSubstring with "start" set to
	 * the index of the character immediately following the find string. Passing -1 for length (or
	 * omitting it) will return the entire string to the right of the find string.
	 * 
	 * String length may be retrieved with:
	 * 
	 *	<setIntLength result="" source=""/>
	 * 
	 * The index of a search string may be found in source with:
	 * 
	 *	<setIntFindString result="" source="" find=""/>
	 *	
	 * The following shortcut string comparisons may also be used instead of using <setIntFindString>
	 * and checking the result:
	 * 
	 *	<setBoolStartsWith result="" source="" find=""/>
	 *	<setBoolEndsWith result="" source="" find=""/>
	 *	<setBoolContains result="" source="" find=""/>
	 *	
	 * Messages are written to the log with this node:
	 *
	 *	<log text=""/>
	 *
	 * This node fails the build with the given message:
	 *
	 *	<error text=""/>
	 *
	 * Conditional execution uses the following form:
	 * 
	 *	<if condition="">
	 *		<true>
	 *			<!-- executes if boolean variable in condition is true -->
	 *		</true>
	 *		<false>
	 *			<!-- executes if boolean variable in condition is false -->
	 *		</false>
	 *	</if>
	 * 
	 * The <true> and <false> blocks are optional.  The condition must be in a boolean variable.
	 * The boolean operator nodes may be combined to create a final state for more complex
	 * conditions:
	 * 
	 *	<setBoolNot result="notDistribution" source="$B(Distribution)/>
	 *	<setBoolIsEqual result="isX86" arg1="$S(Architecture)" arg2="x86"/>
	 *	<setBoolIsEqual result="isX86_64" arg2="$S(Architecture)" arg2="x86_64/">
	 *	<setBoolOr result="isIntel" arg1="$B(isX86)" arg2="$B(isX86_64)"/>
	 *	<setBoolAnd result="intelAndNotDistribution" arg1="$B(isIntel)" arg2="$B(notDistribution)"/>
	 *	<if condition="intelAndNotDistribution">
	 *		<true>
	 *			<!-- do something for Intel if not a distribution build -->
	 *		</true>
	 *	</if>
	 * 
	 * Note the "isIntel" could also be done like this:
	 * 
	 *	<setStringSubstring result="subarch" source="$S(Architecture)" start="0" length="3"/>
	 *	<setBoolIsEqual result="isIntel" arg1="$S(subarch)" arg2="x86"/>
	 * 
	 * Two shortcut nodes are available for conditional execution:
	 * 
	 *	<isArch arch="armeabi-armv7">
	 *		<!-- do stuff -->
	 *	</isArch>
	 * 
	 * is the equivalent of:
	 * 
	 *	<setBoolIsEqual result="temp" arg1="$S(Architecture)" arg2="armeabi-armv7">
	 *	<if condition="temp">
	 *		<true>
	 *			<!-- do stuff -->
	 *		</true>
	 *	</if>
	 *	
	 * and
	 * 
	 *	<isDistribution>
	 *		<!-- do stuff -->
	 *	</isDistribution>
	 *	
	 * is the equivalent of:
	 * 
	 *	<if condition="Distribution">
	 *		<!-- do stuff -->
	 *	</if>
	 * 
	 * Execution may be stopped with:
	 * 
	 *	<return/>
	 *	 
	 * Loops may be created using these nodes:
	 * 
	 *	<while condition="">
	 *		<!-- do stuff -->
	 *	</while>
	 *	
	 *	<break/>
	 *	<continue/>
	 *	
	 * The <while> body will execute until the condition is false or a <break/> is hit.  The
	 * <continue/> will restart execution of the loop if the condition is still true or exit.
	 * 
	 * Note: <break/> outside a <while> body will act the same as <return/>
	 * 
	 * Here is an example loop which writes 1 to 5 to the log, skipping 3.  Note the update of the
	 * while condition should be done before the continue otherwise it may not exit.
	 * 
	 *	<setInt result="index" value="0"/>
	 *	<setBool result="loopRun" value="true"/>
	 *	<while condition="loopRun">
	 *		<setIntAdd result="index" arg1="$I(index)" arg2="1"/>
	 *		<setBoolIsLess result="loopRun" arg1="$I(index)" arg2="5"/>
	 *		<setBoolIsEqual result="indexIs3" arg1="$I(index)" arg2="3"/>
	 *		<if condition="indexIs3">
	 *			<true>
	 *				<continue/>
	 *			</true>
	 *		</if>
	 *		<log text="$I(index)"/>
	 *	</while>
	 *	
	 * It is possible to use variable replacement in generating the result variable
	 * name as well.  This makes the creation of arrays in loops possible:
	 * 
	 *	<setString result="array_$I(index)" value="element $I(index) in array"/>
	 *	
	 * This may be retrieved using the following (value is treated as the variable
	 * name):
	 * 
	 *	<setStringFrom result="out" value="array_$I(index)"/>
	 *	
	 * For boolean and integer types, you may use <setBoolFrom/> and <setIntFrom/>.
	 * 
	 * Nodes for inserting text into the section are as follows:
	 * 
	 *	<insert> body </insert>
	 *	<insertNewline/>
	 *	<insertValue value=""/>
	 *	<insertValueLine value=""/>
	 *	<loadLibrary name="" failmsg=""/>
	 *	
	 * The first one will insert either text or nodes into the returned section
	 * string.  Please note you must use escaped characters for:
	 * 
	 *	< = &lt;
	 *	> = &gt;
	 *	& = &amp;
	 * 
	 *	<insertValue value=""/> evaluates variables in value before insertion.  If value contains
	 * double quote ("), you must escape it with &quot;.
	 * 
	 *	<loadLibrary name="" failmsg=""/> is a shortcut to insert a system.LoadLibrary try/catch
	 * block with an optional logged message for failure to load case.
	 * 
	 * You can do a search and replace in the Output with:
	 * 
	 *	<replace find="" with=""/>
	 * 
	 * Note you can also manipulate the actual $S(Output) directly, the above are more efficient:
	 * 
	 *	<setStringAdd result="Input" arg1="$S(Output)" arg2="sample\n"/>
	 *	<setStringReplace result="Input" source="$S(Output)" find=".LAUNCH" with=".INFO"/>
	 *	
	 * <addNamespace> allows you to add a namespace and associated schema. This can be useful
	 * when attempting to add custom nodes that rely on a namespace other than "android". To use the
	 * node you must provide the name of the namespace and the url for the schema.
	 *
	 *	<addNamespace name="example" url="http://schemas.android.com/example"/>
	 *
	 * <addNamespace> must be used in the init section, so that the namespace is declared on the root manifest
	 * element before any manifest text is parsed. It is skipped with a warning in any other section.
	 *
	 * <addNamespace> only applies to names given as strings to other nodes, such as the name in addAttribute
	 * or the value in setElement. XML that UPL parses, such as the plugin file itself or the xml attribute of
	 * setElement, must still declare its own namespaces with xmlns.
	 *
	 * Do not also declare a namespace added with <addNamespace> in ExtraManifestNodeTags, since the root
	 * manifest element would then have a duplicate attribute and fail to parse.
	 *
	 * The namespace names are shared by all plugins and already include android, dist and tools. Redefining
	 * a name with a different url is skipped with a warning.
	 *
	 * XML manipulation uses the following nodes:
	 * 
	 *	<addElement tag="" name=""/>
	 *	<addElements tag=""> body </addElements>
	 *	<removeElement tag=""/>
	 *	<setStringFromTag result="" tag=""/>
	 *	<setStringFromAttribute result="" tag="" name=""/>
	 *	<setStringFromTagText result="" tag=""/>
	 *	<addAttribute tag="" name="" value=""/>
	 *	<removeAttribute tag="" name=""/>
	 *	<loopElements tag=""> instructions </loopElements>
	 *	
	 * The current element is referenced with tag="$".  Element variables are referenced with $varname
	 * since using $E(varname) will be expanded to the string equivalent of the XML.
	 * 
	 * addElement, addElements, and removeElement by default are applied to all matching tags.  An
	 * optional once="true" attribute may be added to only apply to first matching tag.
	 *
	 * <uses-permission>, <uses-feature>, and <uses-library> are updated with:
	 * 
	 *	<addPermission android:name="" .. />
	 *	<addFeature android:name="" .. />
	 *	<addLibrary android:name="" .. />
	 *
	 * Any attributes in the above commands are copied to the element added to the manifest so you
	 * can do the following, for example:
	 * 
	 *	<addFeature android:name="android.hardware.usb.host" android:required="true"/>
	 *	
	 * Finally, these nodes allow copying of files useful for staging jar and so files:
	 * 
	 *	<copyFile src="" dst="" force=""/>
	 *	<copyDir src="" dst="" force="" required=""/>
	 *
	 * If force is false the file(s) are replaced only if length or timestamp don't match.  Default is true.
	 * If required is true, a missing src or dst attribute, or a missing or empty copyDir source directory, fails the build.  Default is false.
	 *	
	 * The following should be used as the base for the src and dst paths:
	 * 
	 *	$S(PluginDir) = directory the XML file was loaded from
 	 *	$S(EngineDir) = engine directory
	 *	$S(BuildDir) = project's platform appropriate build directory
	 *	
	 * While it is possible to write outside the APK directory, it is not recommended.
	 * 
	 * If you must remove files (like development-only files from distribution builds) you can
	 * use this node:
	 * 
	 *	<deleteFiles filespec="" recursive=""/>
	 *	
	 * It is restricted to only removing files from the BuildDir. If recursive is true it will search all subfolders.
	 * Here is example usage to remove the Oculus Signature Files (osig) from the assets directory:
	 * 
	 *	<deleteFiles filespec="assets/oculussig_*"/>
	 *	
	 * The following sections are evaluated during the packaging or deploy stages:
	 * 
	 * ** For all platforms **
	 *	<!-- init section is always evaluated once per architecture -->
	 * 	<init> </init>
	 * 
	 * ** Android Specific sections **
	 * 	<!-- optional updates applied to AndroidManifest.xml -->
	 * 	<androidManifestUpdates> </androidManifestUpdates>
	 * 	
	 * 	<!-- optional additions to proguard -->
	 * 	<proguardAdditions>	</proguardAdditions>
	 * 	
	 * 	<!-- optional AAR imports additions -->
	 * 	<AARImports> </AARImports>
	 * 	
	 * 	<!-- optional base build.gradle additions -->
	 * 	<baseBuildGradleAdditions>  </baseBuildGradleAdditions>
	 *
	 *	<!-- optional base build.gradle buildscript additions -->
	 *	<buildscriptGradleAdditions>  </buildscriptGradleAdditions>
	 *	
	 * 	<!-- optional app build.gradle additions -->
	 * 	<buildGradleAdditions>  </buildGradleAdditions>
	 * 	
	 * 	<!-- optional additions to generated build.xml before ${sdk.dir}/tools/ant/build.xml import -->
	 * 	<buildXmlPropertyAdditions> </buildXmlPropertyAdditions>
	 *
	 * 	<!-- optional files or directories to copy or delete from Intermediate/Android/APK before ndk-build -->
	 * 	<prebuildCopies> </prebuildCopies>
	 * 	
	 * 	<!-- optional files or directories to copy or delete from Intermediate/Android/APK after ndk-build -->
	 * 	<resourceCopies> </resourceCopies>
	 * 	
	 * 	<!-- optional files or directories to copy or delete from Intermediate/Android/APK before Gradle -->
	 * 	<gradleCopies> </gradleCopies>
	 * 	
	 * 	<!-- optional properties to add to gradle.properties -->
	 * 	<gradleProperties> </gradleProperties>
	 *
	 * 	<!-- optional absolute paths to add to android.sourceSets.main.java.srcDirs in app/build.gradle.
	 *	     Contribute one path per <insertValueLine>, typically using $S(AbsPluginDir). -->
	 * 	<additionalJavaSrcDirs> </additionalJavaSrcDirs>
	 *
 	 * 	<!-- optional parameters to add to Gradle commandline (prefix with a space or will run into previous parameter(s)) -->
	 * 	<gradleParameters> </gradleParameters>
	 *
	 *  <!-- optional minimum SDK API level required -->
	 *  <minimumSDKAPI> </minimumSDKAPI>
	 * 	
	 * 	<!-- optional additions to the GameActivity imports in GameActivity.java -->
	 * 	<gameActivityImportAdditions> </gameActivityImportAdditions>
	 *
	 * 	<!-- optional additions to the GameActivity after imports in GameActivity.java -->
	 *  <gameActivityPostImportAdditions> </gameActivityPostImportAdditions>
	 *  
	 * 	<!-- optional additions to the GameActivity class implements in GameActivity.java (end each line with a comma) -->
	 * 	<gameActivityImplementsAdditions> </gameActivityImplementsAdditions>
	 *
	 * 	<!-- optional additions to the GameActivity class body in GameActivity.java -->
	 * 	<gameActivityClassAdditions> </gameActivityOnClassAdditions>
	 * 	
	 * 	<!-- optional additions to GameActivity onCreate metadata reading in GameActivity.java -->
	 * 	<gameActivityReadMetadata> </gameActivityReadMetadata>
	 * 
	 * 	<!-- optional registration of console command categories, called on first console open.
	 * 	     Use registerConsoleCategory("prefix_Name", new String[]{ "cmd1", "cmd2" }); the name
	 * 	     follows the same convention as the ConsoleCommands .txt asset files -->
	 * 	<gameActivityConsoleCategoryAdditions> </gameActivityConsoleCategoryAdditions>
	 *
	 * 	<!-- optional additions to the very earliest point in GameActivity onCreate in GameActivity.java -->
	 *	<gameActivityOnCreateBeginningAdditions> </gameActivityOnCreateBeginningAdditions>
	 *	
	 *	<!-- optional additions to GameActivity onCreate in GameActivity.java -->
	 *	<gameActivityOnCreateAdditions> </gameActivityOnCreateAdditions>
	 * 	
	 * 	<!-- optional additions to GameActivity onDestroy in GameActivity.java -->
	 * 	<gameActivityOnDestroyAdditions> </gameActivityOnDestroyAdditions>
	 * 	
	 * 	<!-- optional additions to GameActivity onConfigurationChanged in GameActivity.java -->
	 * 	<gameActivityonConfigurationChangedAdditions> </gameActivityonConfigurationChangedAdditions>
	 * 	
	 * 	<!-- optional additions to GameActivity onStart in GameActivity.java -->
	 * 	<gameActivityOnStartAdditions> </gameActivityOnStartAdditions>
	 * 	
	 * 	<!-- optional additions to GameActivity onStop in GameActivity.java -->
	 * 	<gameActivityOnStopAdditions> </gameActivityOnStopAdditions>
	 * 	
	 * 	<!-- optional additions to GameActivity onPause in GameActivity.java -->
	 * 	<gameActivityOnPauseAdditions> </gameActivityOnPauseAdditions>
	 * 	
	 * 	<!-- optional additions to GameActivity onResume in GameActivity.java -->
	 *	<gameActivityOnResumeAdditions>	</gameActivityOnResumeAdditions>
	 *	
	 * 	<!-- optional additions to GameActivity onTopResumeActivity in GameActivity.java -->
	 *	<gameActivityOnTopResumeActivityAdditions>	</gameActivityOnTopResumeActivityAdditions>
	 *	
	 * 	<!-- optional additions to GameActivity onNewIntent in GameActivity.java -->
	 *	<gameActivityOnNewIntentAdditions> </gameActivityOnNewIntentAdditions>
	 *	
	 * 	<!-- optional additions to GameActivity onActivityResult in GameActivity.java -->
	 * 	<gameActivityOnActivityResultAdditions>	</gameActivityOnActivityResultAdditions>
	 * 	
	 * 	<!-- optional additional interfaces that GameApplication can implement in GameApplication.java (must start with a comma and list interfaces using commas) -->
	 * 	<gameApplicationImplementsAdditions> </gameApplicationImplementsAdditions>
	 * 	
	 *	<!-- optional additions to GameApplication onCreate in GameApplication.java (all processes) -->
	 *	<gameApplicationOnCreateAdditionsAlways> </gameApplicationOnCreateAdditionsAlways>
	 *  
	 *	<!-- optional additions to GameApplication onCreate in GameApplication.java (non-PSO processes) -->
	 *	<gameApplicationOnCreateAdditions> </gameApplicationOnCreateAdditions>
	 *  
	 * 	<!-- optional libraries to load in GameActivity.java before libUnreal.so -->
	 * 	<soLoadLibrary>	</soLoadLibrary>
	 * 	
	 * 
	 * Here is the complete list of supported nodes:
	 * 
	 * <isArch arch="">
	 * <isDistribution>
	 * <if> => <true> / <false>
	 * <while condition="">
	 * <return/>
	 * <break/>
	 * <continue/>
	 * <log text=""/>
	 * <insert> </insert>
	 * <insertValue value=""/>
	 * <insertValueLine value=""/>
	 * <replace find="" with=""/>
	 * <copyFile src="" dst=""/>
	 * <copyDir src="" dst=""/>
	 * <loadLibrary name="" failmsg=""/>
	 * <setBool result="" value=""/>
	 * <setBoolEnvVarDefined result="" value=""/>
	 * <setBoolFrom result="" value=""/>
	 * <setBoolFromProperty result="" ini="" section="" property="" default=""/>
	 * <setBoolFromPropertyContains result="" ini="" section="" property="" contains=""/>
	 * <setBoolNot result="" source=""/>
	 * <setBoolAnd result="" arg1="" arg2=""/>
	 * <setBoolOr result="" arg1="" arg2=""/>
	 * <setBoolIsEqual result="" arg1="" arg2=""/>
	 * <setBoolIsLess result="" arg1="" arg2=""/>
	 * <setBoolIsLessEqual result="" arg1="" arg2=""/>
	 * <setBoolIsGreater result="" arg1="" arg2=""/>
	 * <setBoolIsGreaterEqual result="" arg1="" arg2=""/>
	 * <setInt result="" value=""/>
	 * <setIntFrom result="" value=""/>
	 * <setIntFromProperty result="" ini="" section="" property="" default=""/>
	 * <setIntFromPropertyArrayNum result="" ini="" section="" property=""/>
	 * <setIntAdd result="" arg1="" arg2=""/>
	 * <setIntSubtract result="" arg1="" arg2=""/>
	 * <setIntMultiply result="" arg1="" arg2=""/>
	 * <setIntDivide result="" arg1="" arg2=""/>
	 * <setIntLength result="" source=""/>
	 * <setIntFindString result="" source="" find=""/>
	 * <setString result="" value=""/>
	 * <setStringFrom result="" value=""/>
     * <setStringFromEnvVar result="" value=""/>
	 * <setStringFromProperty result="" ini="" section="" property="" default=""/>
	 * <setStringFromPropertyArray result="" ini="" section="" property="" index="" default=""/>
	 * <setStringAdd result="" arg1="" arg2=""/>
	 * <setStringSubstring result="" source="" index="" length=""/>
	 * <setStringSubstringAfterFind result="" source="" find="" length="" default=""/>
	 * <setStringReplace result="" source="" find="" with=""/>
	 * <setStringToLower result="" source=""/>
	 * <setStringToUpper result="" source=""/>
	 * <addNamespace name="" url=""/>
	 * 
	 */

	// Helper struct to initialize aliased namespaces
	struct AliasedXMLNamespace
	{
		public string Alias { get; set; }
		public string Url { get; set; }

		public override string ToString()
		{
			return String.Format("xmlns:{0}=\"{1}\"", Alias, Url);
		}
	}

	class UnrealPluginLanguage
	{
		/** The merged XML program to run */
		private readonly XDocument _xDoc;

		/** XML namespace */
		private readonly XNamespace _xmlDefaultNameSpace;
		private readonly Dictionary<string, XNamespace> _xmlNameSpaceAliases = [];
		private readonly string _xmlRootDefinition;

		private UnrealTargetPlatform _targetPlatform;

		/** Trace flag to enable debugging */
		private static bool s_globalTrace = false;
		private static bool s_globalTraceFilename = false;

		/** Project file reference */
		private readonly FileReference? _projectFile;

		private static XDocument s_xmlDummy = XDocument.Parse("<manifest></manifest>");

		private class UPLContext
		{
			public string Filename;

			/** Variable state */
			public Dictionary<string, bool> BoolVariables;
			public Dictionary<string, int> IntVariables;
			public Dictionary<string, string> StringVariables;
			public Dictionary<string, XElement> ElementVariables;

			/** Local context trace */
			public bool Trace;
			public bool TraceFilename;

			public UPLContext(string inFilename, (string UEArch, string NativeArch) arch, string pluginDir)
			{
				Filename = inFilename;

				BoolVariables = [];
				IntVariables = [];
				StringVariables = [];
				ElementVariables = [];

				if (pluginDir == null || String.IsNullOrEmpty(pluginDir))
				{
					pluginDir = ".";
				}
				StringVariables["PluginDir"] = pluginDir.Replace("\\", "/", StringComparison.Ordinal);
				StringVariables["AbsPluginDir"] = Path.GetFullPath(pluginDir).Replace("\\", "/", StringComparison.Ordinal);

				StringVariables["UnrealArch"] = arch.UEArch;
				StringVariables["Architecture"] = arch.NativeArch;

				Trace = false;
				TraceFilename = false;
			}
		}

		private readonly UPLContext _globalContext;
		private readonly Dictionary<string, UPLContext> _contexts;
		private int _contextIndex;
#pragma warning disable IDE0044 // Make field readonly - this field appears intended to be mutable.
		private string? _lastError;
#pragma warning restore IDE0044
		private readonly ILogger _logger;

		// First entry in InXMLNameSpaceAliases will be used as default namespace
		public UnrealPluginLanguage(FileReference? inProjectFile, List<string> inXMLFiles, List<(string UEArch, string NativeArch)> inArchs, List<AliasedXMLNamespace>? inXMLNameSpaceAliases, UnrealTargetPlatform inTargetPlatform, ILogger inLogger)
		{
			_projectFile = inProjectFile;
			_logger = inLogger;

			_lastError = null;

			_contexts = [];
			_globalContext = new UPLContext("", ("", ""), "");
			_contextIndex = 0;
			
			if (inXMLNameSpaceAliases != null && inXMLNameSpaceAliases.Count > 0)
			{
				_xmlDefaultNameSpace = inXMLNameSpaceAliases[0].Url;

				StringBuilder rootNamespaces = new();
				foreach (AliasedXMLNamespace aliasToNamespace in inXMLNameSpaceAliases)
				{
					_xmlNameSpaceAliases[aliasToNamespace.Alias] = aliasToNamespace.Url;
					rootNamespaces.AppendFormat("xmlns:{0}=\"{1}\" ", aliasToNamespace.Alias, aliasToNamespace.Url);
				}

				_xmlRootDefinition = String.Join(" ", rootNamespaces);
			}
			else
			{
				_xmlDefaultNameSpace = "";
				_xmlRootDefinition = "";
			}
			_targetPlatform = inTargetPlatform;

			string pathPrefix = Path.GetFileName(Directory.GetCurrentDirectory()).Equals("Source", StringComparison.Ordinal) ? ".." : "Engine";

			_xDoc = XDocument.Parse("<root " + _xmlRootDefinition + "></root>");
			foreach (string basename in inXMLFiles)
			{
				string filename = Path.Combine(pathPrefix, basename.Replace("\\", "/", StringComparison.Ordinal));
				_logger.LogInformation("UPL: {FileName}", filename);
				if (File.Exists(filename))
				{
					string pluginDir = Path.GetDirectoryName(filename)!;
					try
					{
						XDocument mergeDoc = XDocument.Load(filename, LoadOptions.SetLineInfo);
						MergeXML(mergeDoc, filename, pluginDir, inArchs);
					}
					catch (Exception e)
					{
						_lastError = String.Format("Unreal Plugin file {0} parsing failed! {1}", filename, e);
						_logger.LogError("\n{LastError}", _lastError);
					}
				}
				else
				{
					_lastError = String.Format("Unreal Plugin file {0} missing!", filename);
					_logger.LogError("\n{LastError}", _lastError);
					_logger.LogInformation("\nCWD: {Cwd}", Directory.GetCurrentDirectory());
				}
			}
		}

		public string? GetLastError() { return _lastError; }

		public static bool GetTrace() { return s_globalTrace; }
		public static void SetTrace() { s_globalTrace = true; }
		public static void ClearTrace() { s_globalTrace = false; }
		public static bool GetTraceFilename() { return s_globalTraceFilename; }
		public static void SetTraceFilename() { s_globalTraceFilename = true; }
		public static void ClearTraceFilename() { s_globalTraceFilename = false; }

		public IoHash GetUPLHash()
		{
			return IoHash.Compute(_xDoc.ToString());
		}

		public List<AliasedXMLNamespace> GetNamespaces()
		{
			List<AliasedXMLNamespace> namespaces = [];
			foreach (KeyValuePair<string, XNamespace> pair in _xmlNameSpaceAliases)
			{
				namespaces.Add(new AliasedXMLNamespace() { Alias = pair.Key, Url = pair.Value.ToString() });
			}
			return namespaces;
		}

		public bool MergeXML(XDocument mergeDoc, string filename, string pluginDir, List<(string UEArch, string NativeArch)> archs)
		{
			if (mergeDoc == null)
			{
				return false;
			}

			// create a context for each architecture
			_contextIndex++;
			foreach ((string UEArch, string NativeArch) arch in archs)
			{
				UPLContext context = new(filename, arch, pluginDir);
				_contexts[arch.NativeArch + "_" + _contextIndex] = context;
			}

			// line numbers are lost in the merge so add them as an attribute for later tracing of warnings/errors
			foreach (XElement element in mergeDoc.Root!.Descendants())
			{
				if (((IXmlLineInfo)element).HasLineInfo())
				{
					element.Add(new XAttribute("__line", ((IXmlLineInfo)element).LineNumber));
				}
			}

			// merge in the nodes
			foreach (XElement element in mergeDoc.Root!.Elements())
			{
				XElement? parent = _xDoc.Root!.Element(element.Name);
				if (parent != null)
				{
					XElement entry = new("Context", new XAttribute("index", _contextIndex.ToString()));
					entry.Add(element.Elements());
					parent.Add(entry);
				}
				else
				{
					XElement entry = new("Context", new XAttribute("index", _contextIndex.ToString()));
					entry.Add(element.Elements());
					XElement baseElement = new(element.Name);
					baseElement.Add(entry);
					_xDoc.Root.Add(baseElement);
				}
			}

			return true;
		}

		public void SaveXML(string filename)
		{
			_xDoc?.Save(filename);
		}

		private static string DumpContext(UPLContext context)
		{
			StringBuilder text = new();
			foreach (KeyValuePair<string, bool> variable in context.BoolVariables)
			{
				text.AppendLine(String.Format("\tbool {0} = {1}", variable.Key, variable.Value ? "true" : "false"));
			}
			foreach (KeyValuePair<string, int> variable in context.IntVariables)
			{
				text.AppendLine(String.Format("\tint {0} = {1}", variable.Key, variable.Value));
			}
			foreach (KeyValuePair<string, string> variable in context.StringVariables)
			{
				text.AppendLine(String.Format("\tstring {0} = {1}", variable.Key, variable.Value));
			}
			foreach (KeyValuePair<string, XElement> variable in context.ElementVariables)
			{
				text.AppendLine(String.Format("\telement {0} = {1}", variable.Key, variable.Value));
			}
			return text.ToString();
		}

		public string DumpVariables()
		{
			string result = "Global Context:\n" + DumpContext(_globalContext);
			foreach (KeyValuePair<string, UPLContext> context in _contexts)
			{
				result += "Context " + context.Key + ": " + context.Value.StringVariables["PluginDir"] + "\n" + DumpContext(context.Value);
			}
			return result;
		}

		private bool GetCondition(UPLContext context, XElement node, string? condition, out bool result)
		{
			result = false;

			if (condition == null)
			{
				return false;
			}

			if (!context.BoolVariables.TryGetValue(condition, out result))
			{
				if (!_globalContext.BoolVariables.TryGetValue(condition, out result))
				{
					_logger.LogWarning("\nMissing condition '{Condition}' in '{Node}' (skipping instruction)", condition, TraceNodeString(context, node));
					return false;
				}
			}
			return true;
		}

		private string ExpandVariables(UPLContext context, string inputString)
		{
			string result = inputString;
			for (int idx = result.IndexOf("$B(", StringComparison.Ordinal); idx != -1; idx = result.IndexOf("$B(", idx, StringComparison.Ordinal))
			{
				// Find the end of the variable name
				int endIdx = result.IndexOf(')', idx + 3);
				if (endIdx == -1)
				{
					break;
				}

				// Extract the variable name from the string
				string name = result.Substring(idx + 3, endIdx - (idx + 3));

				// Find the value for it, either from the dictionary or the environment block
				bool value;
				if (!context.BoolVariables.TryGetValue(name, out value))
				{
					if (!_globalContext.BoolVariables.TryGetValue(name, out value))
					{
						idx = endIdx + 1;
						continue;
					}
				}

				// Replace the variable, or skip past it
				result = String.Concat(result.AsSpan(0, idx), value ? "true" : "false", result.AsSpan(endIdx + 1));
			}
			for (int idx = result.IndexOf("$I(", StringComparison.Ordinal); idx != -1; idx = result.IndexOf("$I(", idx, StringComparison.Ordinal))
			{
				// Find the end of the variable name
				int endIdx = result.IndexOf(')', idx + 3);
				if (endIdx == -1)
				{
					break;
				}

				// Extract the variable name from the string
				string name = result.Substring(idx + 3, endIdx - (idx + 3));

				// Find the value for it, either from the dictionary or the environment block
				int value;
				if (!context.IntVariables.TryGetValue(name, out value))
				{
					if (!_globalContext.IntVariables.TryGetValue(name, out value))
					{
						idx = endIdx + 1;
						continue;
					}
				}

				// Replace the variable, or skip past it
				result = String.Concat(result.AsSpan(0, idx), value.ToString(), result.AsSpan(endIdx + 1));
			}
			for (int idx = result.IndexOf("$S(", StringComparison.Ordinal); idx != -1; idx = result.IndexOf("$S(", idx, StringComparison.Ordinal))
			{
				// Find the end of the variable name
				int endIdx = result.IndexOf(')', idx + 3);
				if (endIdx == -1)
				{
					break;
				}

				// Extract the variable name from the string
				string name = result.Substring(idx + 3, endIdx - (idx + 3));

				// Find the value for it, either from the dictionary or the environment block
				string? value;
				if (!context.StringVariables.TryGetValue(name, out value))
				{
					if (!_globalContext.StringVariables.TryGetValue(name, out value))
					{
						idx = endIdx + 1;
						continue;
					}
				}

				// Replace the variable, or skip past it
				result = String.Concat(result.AsSpan(0, idx), value, result.AsSpan(endIdx + 1));
			}
			for (int idx = result.IndexOf("$E(", StringComparison.Ordinal); idx != -1; idx = result.IndexOf("$E(", idx, StringComparison.Ordinal))
			{
				// Find the end of the variable name
				int endIdx = result.IndexOf(')', idx + 3);
				if (endIdx == -1)
				{
					break;
				}

				// Extract the variable name from the string
				string name = result.Substring(idx + 3, endIdx - (idx + 3));

				// Find the value for it, either from the dictionary or the environment block
				XElement? value;
				if (!context.ElementVariables.TryGetValue(name, out value))
				{
					if (!_globalContext.ElementVariables.TryGetValue(name, out value))
					{
						idx = endIdx + 1;
						continue;
					}
				}

				// Replace the variable, or skip past it
				result = result.Substring(0, idx) + value + result.Substring(endIdx + 1);
			}
			return result;
		}

		private static string TraceNodeString(UPLContext context, XElement node, bool showFilename = true)
		{
			XAttribute? lineAttrib = null;
			string result = node.Name.ToString();
			foreach (XAttribute attrib in node.Attributes())
			{
				string attribStr = attrib.ToString();
				if (attribStr.StartsWith("__line=", StringComparison.Ordinal))
				{
					lineAttrib = attrib;
				}
				else
				{
					result += " " + attribStr;
				}
			}

			if (showFilename)
			{
				result += ", File: " + context.Filename;
			}
			if (lineAttrib != null)
			{
				result += ", Line: " + lineAttrib.Value;
			}

			return result;
		}

		private static bool StringToBool(string? input)
		{
			if (input == null)
			{
				return false;
			}
			return !(
				input.Equals("0", StringComparison.OrdinalIgnoreCase) ||
				input.Equals("false", StringComparison.OrdinalIgnoreCase) ||
				input.Equals("off", StringComparison.OrdinalIgnoreCase) ||
				input.Equals("no", StringComparison.OrdinalIgnoreCase)
			);
		}

		private int StringToInt(UPLContext context, XElement node, string? input)
		{
			if (!Int32.TryParse(input, out int result))
			{
				_logger.LogWarning("\nInvalid integer '{Input}' in '{Node}' (defaulting to 0)", input, TraceNodeString(context, node));
			}
			return result;
		}

		[return: NotNullIfNotNull(nameof(fallback))]
		private string? GetAttribute(UPLContext context, XElement node, string attributeName, bool expand = true, bool required = true, string? fallback = null)
		{
			XAttribute? attribute = node.Attribute(attributeName);
			if (attribute == null)
			{
				if (required)
				{
					_logger.LogWarning("\nMissing attribute '{Attribute}' in '{Node}' (skipping instruction)", attributeName, TraceNodeString(context, node));
				}
				return fallback;
			}
			string result = attribute.Value;
			return expand ? ExpandVariables(context, result) : result;
		}

		[return: NotNullIfNotNull(nameof(fallback))]
		private string? GetAttributeWithNamespace(UPLContext context, XElement node, XNamespace xmlNamespace, string attributeName, bool expand = true, bool required = true, string? fallback = null)
		{
			XAttribute? attribute = node.Attribute(xmlNamespace + attributeName);
			if (attribute == null)
			{
				if (required)
				{
					_logger.LogWarning("\nMissing attribute '{Attribute}' in '{Node}' (skipping instruction)", attributeName, TraceNodeString(context, node));
				}
				return fallback;
			}
			string result = attribute.Value;
			return expand ? ExpandVariables(context, result) : result;
		}

		private static Dictionary<string, ConfigCacheIni_UPL>? s_configCache = null;

		// Plugins whose config is layered over the project config for ini reads, set by Init
		private IReadOnlyList<DirectoryReference> _configPluginDirectories = [];

		private ConfigCacheIni_UPL GetConfigCacheIni_UPL(string baseIniName)
		{
			s_configCache ??= [];
			string key = baseIniName + String.Join(";", _configPluginDirectories.Select(x => x.FullName));
			if (!s_configCache.TryGetValue(key, out ConfigCacheIni_UPL? config))
			{
				// note: use our own ConfigCacheIni since EngineConfiguration.cs only parses RequiredSections!
				config = ConfigCacheIni_UPL.CreateConfigCacheIni_UPL(_targetPlatform, baseIniName, DirectoryReference.FromFile(_projectFile), _logger, additionalPluginDirs: _configPluginDirectories);
				s_configCache.Add(key, config);
			}
			return config;
		}

		private static bool FilesAreDifferent(string sourceFilename, string destFilename, ILogger logger)
		{
			// source must exist
			FileInfo sourceInfo = new(sourceFilename);
			if (!sourceInfo.Exists)
			{
				logger.LogInformation("File {SourceFilename} does not exist", sourceFilename);
				return false;
			}

			// different if destination doesn't exist
			FileInfo destInfo = new(destFilename);
			if (!destInfo.Exists)
			{
				return true;
			}

			// file lengths differ?
			if (sourceInfo.Length != destInfo.Length)
			{
				return true;
			}

			// validate timestamps
			TimeSpan diff = destInfo.LastWriteTimeUtc - sourceInfo.LastWriteTimeUtc;
			if (diff.TotalSeconds < -1 || diff.TotalSeconds > 1)
			{
				return true;
			}

			// could check actual bytes just to be sure, but good enough
			return false;
		}

		private static void CopyFileDirectory(string sourceDir, string destDir, ILogger logger, bool force = false, bool required = false)
		{
			if (!Directory.Exists(sourceDir))
			{
				if (required)
				{
					throw new BuildException("copyDir: required directory {0} does not exist", sourceDir);
				}
				return;
			}

			string[] files = Directory.GetFiles(sourceDir, "*.*", SearchOption.AllDirectories);
			if (required && files.Length == 0)
			{
				throw new BuildException("copyDir: required directory {0} is empty", sourceDir);
			}
			foreach (string filename in files)
			{
				// make the dst filename with the same structure as it was in SourceDir
				string destFilename = Path.Combine(destDir, Utils.MakePathRelativeTo(filename, sourceDir));

				if (force || FilesAreDifferent(filename, destFilename, logger))
				{
					if (File.Exists(destFilename))
					{
						File.SetAttributes(destFilename, FileAttributes.Normal);
						File.Delete(destFilename);
					}

					// make the subdirectory if needed
					string destSubdir = Path.GetDirectoryName(destFilename)!;
					if (!Directory.Exists(destSubdir))
					{
						Directory.CreateDirectory(destSubdir);
					}

					File.Copy(filename, destFilename);

					// remove any read only flags and keep timestamp
					FileInfo destFileInfo = new(destFilename);
					destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
					File.SetLastWriteTimeUtc(destFilename, File.GetLastWriteTimeUtc(filename));
				}
			}
		}

		private static void DeleteFiles(string filespec, bool recursive, ILogger logger)
		{
			string baseDir = Path.GetDirectoryName(filespec)!;
			string mask = Path.GetFileName(filespec);

			if (!Directory.Exists(baseDir))
			{
				return;
			}

			string[] files = Directory.GetFiles(baseDir, mask, recursive ? SearchOption.AllDirectories : SearchOption.TopDirectoryOnly);
			foreach (string filename in files)
			{
				File.SetAttributes(filename, FileAttributes.Normal);
				File.Delete(filename);
				logger.LogInformation("\nDeleted file {Filename}", filename);
			}
		}

		XNamespace? TrimNamespaceAliasFromName(ref string name)
		{
			int index = name.IndexOf(':', StringComparison.Ordinal);
			if (index >= 0)
			{
				XNamespace? xmlNamespace;
				string namespaceAlias = name.Substring(0, index);
				if (!_xmlNameSpaceAliases.TryGetValue(namespaceAlias, out xmlNamespace))
				{
					xmlNamespace = _xmlDefaultNameSpace;
				}
				name = name.Substring(index + 1);
				return xmlNamespace;
			}
			else
			{
				return null;
			}
		}
		private void AddAttribute(XElement element, string name, string value)
		{
			XNamespace? xmlNameSpace = TrimNamespaceAliasFromName(ref name);
			XAttribute? attribute = element.Attribute(xmlNameSpace != null? xmlNameSpace + name : name);

			if (attribute != null)
			{
				attribute.SetValue(value);
			}
			else
			{
				element.Add(new XAttribute(xmlNameSpace != null ? xmlNameSpace + name : name, value));
			}
		}

		private void RemoveAttribute(XElement element, string name)
		{
			XNamespace? xmlNameSpace = TrimNamespaceAliasFromName(ref name);
			XAttribute? attribute = element.Attribute(xmlNameSpace != null ? xmlNameSpace + name : name);

			attribute?.Remove();
		}

		private static void AddElements(XElement target, XElement source)
		{
			if (source.HasElements)
			{
				foreach (XElement index in source.Elements())
				{
					//					if (Target.Element(Index.Name) == null)
					{
						target.Add(index);
					}
				}
			}
		}

		public string ProcessPluginNode(string architecture, string nodeName, string input)
		{
			return ProcessPluginNode(architecture, nodeName, input, ref s_xmlDummy);
		}

		[SuppressMessage("Maintainability", "CA1505:Avoid unmaintainable code", Justification = "@TODO Refactor into smaller methods")]
		public string ProcessPluginNode(string architecture, string nodeName, string input, ref XDocument xmlWork)
		{
			// add all instructions to execution list
			Stack<XElement> executionStack = new();
			XElement? startNode = _xDoc.Root!.Element(nodeName);
			if (startNode != null)
			{
				foreach (XElement instruction in startNode.Elements().Reverse())
				{
					executionStack.Push(instruction);
				}
			}

			if (executionStack.Count == 0)
			{
				return input;
			}

			Stack<UPLContext> contextStack = new();
			UPLContext currentContext = _globalContext;

			// update Output in global context
			_globalContext.StringVariables["Output"] = input;

			Stack<XElement> elementStack = new();
			XElement currentElement = xmlWork.Elements().First();

			// run the instructions
			while (executionStack.Count > 0)
			{
				XElement node = executionStack.Pop();
				if (s_globalTrace || currentContext.Trace)
				{
					_logger.LogInformation("Execute: '{Node}'", TraceNodeString(currentContext, node, s_globalTraceFilename || currentContext.TraceFilename));
				}
				switch (node.Name.ToString())
				{
					case "trace":
						{
							string? traceFilename = GetAttribute(currentContext, node, "filename");
							if (traceFilename != null)
							{
								currentContext.TraceFilename = StringToBool(traceFilename);
							}
							string? enable = GetAttribute(currentContext, node, "enable");
							if (enable != null)
							{
								currentContext.Trace = StringToBool(enable);
								if (!s_globalTrace && currentContext.Trace)
								{
									_logger.LogInformation("Context: '{Context}' using Architecture='{Arch}', NodeName='{NodeName}', Input='{Input}'", currentContext.StringVariables["PluginDir"], architecture, nodeName, input);
								}
							}
						}
						break;

					case "dumpvars":
						{
							if (!s_globalTrace && !currentContext.Trace)
							{
								_logger.LogInformation("Context: '{Context}' using Architecture='{Arch}', NodeName='{NodeName}', Input='{Input}'", currentContext.StringVariables["PluginDir"], architecture, nodeName, input);
							}
							_logger.LogInformation("Variables:\n{Variables}", DumpContext(currentContext));
						}
						break;

					case "Context":
						{
							contextStack.Push(currentContext);
							string? index = GetAttribute(currentContext, node, "index");
							currentContext = _contexts[architecture + "_" + index];
							executionStack.Push(new XElement("PopContext"));
							foreach (XElement instruction in node.Elements().Reverse())
							{
								executionStack.Push(instruction);
							}

							if (s_globalTrace || currentContext.Trace)
							{
								_logger.LogInformation("Context: '{Context}' using Architecture='{Arch}', NodeName='{NodeName}', Input='{Input}'", currentContext.StringVariables["PluginDir"], architecture, nodeName, input);
							}
						}
						break;

					case "PopContext":
						{
							currentContext = contextStack.Pop();
						}
						break;

					case "PopElement":
						{
							currentElement = elementStack.Pop();
						}
						break;

					case "isArch":
						{
							string? arch = GetAttribute(currentContext, node, "arch");
							if (arch != null && arch.Equals(architecture, StringComparison.Ordinal))
							{
								foreach (XElement instruction in node.Elements().Reverse())
								{
									executionStack.Push(instruction);
								}
							}
						}
						break;

					case "isDistribution":
						{
							if (GetCondition(currentContext, node, "Distribution", out bool result))
							{
								if (result)
								{
									foreach (XElement instruction in node.Elements().Reverse())
									{
										executionStack.Push(instruction);
									}
								}
							}
						}
						break;

					case "if":
						{
							bool result;
							if (GetCondition(currentContext, node, GetAttribute(currentContext, node, "condition"), out result))
							{
								XElement? resultNode = node.Element(result ? "true" : "false");
								if (resultNode != null)
								{
									foreach (XElement instruction in resultNode.Elements().Reverse())
									{
										executionStack.Push(instruction);
									}
								}
							}
						}
						break;

					case "while":
						{
							bool result;
							if (GetCondition(currentContext, node, GetAttribute(currentContext, node, "condition"), out result))
							{
								if (result)
								{
									IEnumerable<XElement> resultNode = node.Elements();
									if (resultNode != null)
									{
										executionStack.Push(node);
										foreach (XElement instruction in resultNode.Reverse())
										{
											executionStack.Push(instruction);
										}
									}
								}
							}
						}
						break;

					case "return":
						{
							while (executionStack.Count > 0)
							{
								executionStack.Pop();
							}
						}
						break;

					case "break":
						{
							// remove up to while (or acts like a return if outside by removing everything)
							while (executionStack.Count > 0)
							{
								node = executionStack.Pop();
								if (node.Name.ToString().Equals("while", StringComparison.Ordinal))
								{
									break;
								}
							}
						}
						break;

					case "continue":
						{
							// remove up to while (or acts like a return if outside by removing everything)
							while (executionStack.Count > 0)
							{
								node = executionStack.Pop();
								if (node.Name.ToString().Equals("while", StringComparison.Ordinal))
								{
									executionStack.Push(node);
									break;
								}
							}
						}
						break;

					case "log":
						{
							string? text = GetAttribute(currentContext, node, "text");
							if (text != null)
							{
								_logger.LogInformation("{Message}", text);
							}
						}
						break;

					case "error":
						{
							string text = GetAttribute(currentContext, node, "text", true, false) ?? "build stopped by <error> node";
							throw new BuildException("{0}", text);
						}

					case "loopElements":
						{
							string? tag = GetAttribute(currentContext, node, "tag");
							elementStack.Push(currentElement);
							executionStack.Push(new XElement("PopElement"));
							IEnumerable<XElement> workList = (tag == "$") ? currentElement.Elements().Reverse() : currentElement.Descendants(tag).Reverse();
							foreach (XElement workNode in workList)
							{
								foreach (XElement instruction in node.Elements().Reverse())
								{
									executionStack.Push(instruction);
								}
								elementStack.Push(workNode);
								executionStack.Push(new XElement("PopElement"));
							}
						}
						break;

					case "addAttribute":
						{
							string? tag = GetAttribute(currentContext, node, "tag");
							string? name = GetAttribute(currentContext, node, "name");
							string? value = GetAttribute(currentContext, node, "value");
							if (tag != null && name != null && value != null)
							{
								if (tag.StartsWith('$'))
								{
									XElement? target = currentElement;
									if (tag.Length > 1)
									{
										if (!currentContext.ElementVariables.TryGetValue(tag.Substring(1), out target))
										{
											if (!_globalContext.ElementVariables.TryGetValue(tag.Substring(1), out target))
											{
												_logger.LogWarning("Missing element variable '{Tag}' in '{Node}' (skipping instruction)", tag, TraceNodeString(currentContext, node));
												continue;
											}
										}
									}
									AddAttribute(target!, name, value);
								}
								else
								{
									if (currentElement.Name.ToString().Equals(tag, StringComparison.Ordinal))
									{
										AddAttribute(currentElement, name, value);
									}
									foreach (XElement workNode in currentElement.Descendants(tag))
									{
										AddAttribute(workNode, name, value);
									}
								}
							}
						}
						break;

					case "removeAttribute":
						{
							string? tag = GetAttribute(currentContext, node, "tag");
							string? name = GetAttribute(currentContext, node, "name");
							if (tag != null && name != null)
							{
								if (tag.StartsWith('$'))
								{
									XElement? target = currentElement;
									if (tag.Length > 1)
									{
										if (!currentContext.ElementVariables.TryGetValue(tag.Substring(1), out target))
										{
											if (!_globalContext.ElementVariables.TryGetValue(tag.Substring(1), out target))
											{
												_logger.LogInformation("\nMissing element variable '{Tag}' in '{Node}' (skipping instruction)", tag, TraceNodeString(currentContext, node));
												continue;
											}
										}
									}
									RemoveAttribute(target, name);
								}
								else
								{
									if (currentElement.Name.ToString().Equals(tag, StringComparison.Ordinal))
									{
										RemoveAttribute(currentElement, name);
									}
									foreach (XElement workNode in currentElement.Descendants(tag))
									{
										RemoveAttribute(workNode, name);
									}
								}
							}
						}
						break;

					case "addPermission":
						{
							string? name = GetAttributeWithNamespace(currentContext, node, _xmlDefaultNameSpace, "name");
							if (name != null)
							{
								// make sure it isn't already added
								bool found = false;
								foreach (XElement element in xmlWork.Descendants("uses-permission"))
								{
									XAttribute? attribute = element.Attribute(_xmlDefaultNameSpace + "name");
									if (attribute != null)
									{
										if (attribute.Value == name)
										{
											found = true;
											break;
										}
									}
								}

								// add it if not found
								if (!found)
								{
									// Get the attributes and apply any variable expansion needed
									List<XAttribute> attributeList = [.. node.Attributes()];
									foreach (XAttribute attribute in attributeList)
									{
										string newValue = ExpandVariables(currentContext, attribute.Value);
										attribute.SetValue(newValue);
									}

									xmlWork.Element("manifest")?.Add(new XElement("uses-permission", attributeList));
								}
							}
						}
						break;

					case "removePermission":
						{
							string? name = GetAttributeWithNamespace(currentContext, node, _xmlDefaultNameSpace, "name");
							if (name != null)
							{
								foreach (XElement element in xmlWork.Descendants("uses-permission"))
								{
									XAttribute? attribute = element.Attribute(_xmlDefaultNameSpace + "name");
									if (attribute != null)
									{
										if (attribute.Value == name)
										{
											element.Remove();
											break;
										}
									}
								}
							}
						}
						break;

					case "addFeature":
						{
							string? name = GetAttributeWithNamespace(currentContext, node, _xmlDefaultNameSpace, "name");
							if (name != null)
							{
								// make sure it isn't already added
								bool found = false;
								foreach (XElement element in xmlWork.Descendants("uses-feature"))
								{
									XAttribute? attribute = element.Attribute(_xmlDefaultNameSpace + "name");
									if (attribute != null)
									{
										if (attribute.Value == name)
										{
											found = true;
											break;
										}
									}
								}

								// add it if not found
								if (!found)
								{
									// Get the attributes and apply any variable expansion needed
									List<XAttribute> attributeList = [.. node.Attributes()];
									foreach (XAttribute attribute in attributeList)
									{
										string newValue = ExpandVariables(currentContext, attribute.Value);
										attribute.SetValue(newValue);
									}

									xmlWork.Element("manifest")?.Add(new XElement("uses-feature", attributeList));
								}
							}
						}
						break;

					case "removeFeature":
						{
							string? name = GetAttributeWithNamespace(currentContext, node, _xmlDefaultNameSpace, "name");
							if (name != null)
							{
								foreach (XElement element in xmlWork.Descendants("uses-feature"))
								{
									XAttribute? attribute = element.Attribute(_xmlDefaultNameSpace + "name");
									if (attribute != null)
									{
										if (attribute.Value == name)
										{
											element.Remove();
											break;
										}
									}
								}
							}
						}
						break;

					case "addLibrary":
						{
							string? name = GetAttributeWithNamespace(currentContext, node, _xmlDefaultNameSpace, "name");
							if (name != null)
							{
								// make sure it isn't already added
								bool found = false;
								foreach (XElement element in xmlWork.Descendants("uses-library"))
								{
									XAttribute? attribute = element.Attribute(_xmlDefaultNameSpace + "name");
									if (attribute != null)
									{
										if (attribute.Value == name)
										{
											found = true;
											break;
										}
									}
								}

								// add it if not found
								if (!found)
								{
									// Get the attributes and apply any variable expansion needed
									List<XAttribute> attributeList = [.. node.Attributes()];
									foreach (XAttribute attribute in attributeList)
									{
										string newValue = ExpandVariables(currentContext, attribute.Value);
										attribute.SetValue(newValue);
									}

									xmlWork.Element("manifest")?.Element("application")?.Add(new XElement("uses-library", attributeList));
								}
							}
						}
						break;

					case "removeLibrary":
						{
							string? name = GetAttributeWithNamespace(currentContext, node, _xmlDefaultNameSpace, "name");
							if (name != null)
							{
								foreach (XElement element in xmlWork.Descendants("uses-library"))
								{
									XAttribute? attribute = element.Attribute(_xmlDefaultNameSpace + "name");
									if (attribute != null)
									{
										if (attribute.Value == name)
										{
											element.Remove();
											break;
										}
									}
								}
							}
						}
						break;

					case "removeElement":
						{
							string? tag = GetAttribute(currentContext, node, "tag");
							bool once = StringToBool(GetAttribute(currentContext, node, "once", true, false));
							if (tag != null)
							{
								if (tag == "$")
								{
									XElement parent = currentElement.Parent!;
									currentElement.Remove();
									currentElement = parent;
								}
								else
								{
									// use a list since Remove() may modify it
									foreach (XElement element in xmlWork.Descendants(tag).ToList())
									{
										element.Remove();
										if (once)
										{
											break;
										}
									}
								}
							}
						}
						break;

					case "addElement":
						{
							string? tag = GetAttribute(currentContext, node, "tag");
							string? name = GetAttribute(currentContext, node, "name");
							bool once = StringToBool(GetAttribute(currentContext, node, "once", true, false));
							if (tag != null && name != null)
							{
								XElement? element;
								if (!currentContext.ElementVariables.TryGetValue(name, out element))
								{
									if (!_globalContext.ElementVariables.TryGetValue(name, out element))
									{
										_logger.LogWarning("Missing element variable '{Name}' in '{Node}' (skipping instruction)", name, TraceNodeString(currentContext, node));
										continue;
									}
								}
								if (tag.StartsWith('$'))
								{
									XElement? target = currentElement;
									if (tag.Length > 1)
									{
										if (!currentContext.ElementVariables.TryGetValue(tag.Substring(1), out target))
										{
											if (!_globalContext.ElementVariables.TryGetValue(tag.Substring(1), out target))
											{
												_logger.LogWarning("Missing element variable '{Name}' in '{Node}' (skipping instruction)", tag, TraceNodeString(currentContext, node));
												continue;
											}
										}
									}
									target.Add(new XElement(element));
								}
								else
								{
									if (currentElement.Name.ToString().Equals(tag, StringComparison.Ordinal))
									{
										currentElement.Add(new XElement(element));
									}

									// make sure we don't recurse forever if Tag is in Element
									List<XElement> addSet = [];
									foreach (XElement workNode in currentElement.Descendants(tag))
									{
										addSet.Add(workNode);
										if (once)
										{
											break;
										}
									}
									foreach (XElement workNode in addSet)
									{
										workNode.Add(new XElement(element));
									}
								}
							}
						}
						break;

					case "addElements":
						{
							string? tag = GetAttribute(currentContext, node, "tag");
							bool once = StringToBool(GetAttribute(currentContext, node, "once", true, false));
							if (tag != null)
							{
								if (tag.StartsWith('$'))
								{
									XElement? target = currentElement;
									if (tag.Length > 1)
									{
										if (!currentContext.ElementVariables.TryGetValue(tag.Substring(1), out target))
										{
											if (!_globalContext.ElementVariables.TryGetValue(tag.Substring(1), out target))
											{
												_logger.LogWarning("Missing element variable '{Tag}' in '{Node}' (skipping instruction)", tag, TraceNodeString(currentContext, node));
												continue;
											}
										}
									}
									AddElements(target, node);
								}
								else
								{
									if (currentElement.Name.ToString().Equals(tag, StringComparison.Ordinal))
									{
										AddElements(currentElement, node);
									}

									// make sure we don't recurse forever if Tag is in Node
									List<XElement> addSet = [];
									foreach (XElement workNode in currentElement.Descendants(tag))
									{
										addSet.Add(workNode);
										if (once)
										{
											break;
										}
									}
									foreach (XElement workNode in addSet)
									{
										AddElements(workNode, node);
									}
								}
							}
						}
						break;

					case "insert":
						{
							if (node.HasElements)
							{
								foreach (XElement element in node.Elements())
								{
									string value = element.ToString().Replace(" " + _xmlRootDefinition + " ", "", StringComparison.Ordinal);
									_globalContext.StringVariables["Output"] += value + "\n";
								}
							}
							else
							{
								string value = node.Value.ToString();

								// trim trailing tabs
								int index = value.Length;
								while (index > 0 && value[index - 1] == '\t')
								{
									index--;
								}
								if (index < value.Length)
								{
									value = value.Substring(0, index);
								}

								// trim leading newlines
								index = 0;
								while (index < value.Length && value[index] == '\n')
								{
									index++;
								}

								if (index < value.Length)
								{
									_globalContext.StringVariables["Output"] += value.Substring(index);
								}
							}
						}
						break;

					case "insertNewline":
						_globalContext.StringVariables["Output"] += "\n";
						break;

					case "insertValue":
						{
							string? value = GetAttribute(currentContext, node, "value");
							if (value != null)
							{
								_globalContext.StringVariables["Output"] += value;
							}
						}
						break;

					case "insertValueLine":
						{
							string? value = GetAttribute(currentContext, node, "value");
							if (value != null)
							{
								_globalContext.StringVariables["Output"] += value + "\n";
							}
						}
						break;

					case "replace":
						{
							string? find = GetAttribute(currentContext, node, "find");
							string? with = GetAttribute(currentContext, node, "with");
							if (find != null && with != null)
							{
								_globalContext.StringVariables["Output"] = _globalContext.StringVariables["Output"].Replace(find, with, StringComparison.Ordinal);
							}
						}
						break;

					case "copyFile":
						{
							string? src = GetAttribute(currentContext, node, "src");
							string? dst = GetAttribute(currentContext, node, "dst");
							bool force = StringToBool(GetAttribute(currentContext, node, "force", true, false, "true"));
							if (src != null && dst != null)
							{
								if (File.Exists(src))
								{
									// check to see if newer than last time we copied
									if (force || FilesAreDifferent(src, dst, _logger))
									{
										if (File.Exists(dst))
										{
											File.SetAttributes(dst, FileAttributes.Normal);
											File.Delete(dst);
										}
										Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
										File.Copy(src, dst, true);
										_logger.LogInformation("File {Src} copied to {Dst}", src, dst);

										// remove any read only flags and keep timestamp
										FileInfo destFileInfo = new(dst);
										destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
										File.SetLastWriteTimeUtc(dst, File.GetLastWriteTimeUtc(src));
									}
								}
								else
								{
									_logger.LogInformation("File {Src} does not exist, not copied!", src);
								}
							}
						}
						break;

					case "copyDir":
						{
							string? src = GetAttribute(currentContext, node, "src");
							string? dst = GetAttribute(currentContext, node, "dst");
							bool force = StringToBool(GetAttribute(currentContext, node, "force", true, false, "true"));
							bool required = StringToBool(GetAttribute(currentContext, node, "required", true, false, "false"));
							if (src != null && dst != null)
							{
								CopyFileDirectory(src, dst, _logger, force, required);
								_logger.LogInformation("\nDirectory {Src} copied to {Dst} ({Force})", src, dst, force);
							}
							else if (required)
							{
								throw new BuildException("copyDir: required copy is missing src or dst in '{0}'", TraceNodeString(currentContext, node));
							}
						}
						break;

					case "deleteFiles":
						{
							string? filespec = GetAttribute(currentContext, node, "filespec");
							bool recursive = StringToBool(GetAttribute(currentContext, node, "recursive", true, false, "false"));
							if (filespec != null)
							{
								if (filespec.Contains(':', StringComparison.Ordinal) || filespec.Contains("..", StringComparison.Ordinal))
								{
									_logger.LogInformation("\nFilespec {FileSpec} not allowed; ignored.", filespec);
								}
								else
								{
									// force relative to BuildDir (and only from global context so someone doesn't try to be clever)
									DeleteFiles(Path.Combine(_globalContext.StringVariables["BuildDir"], filespec), recursive, _logger);
								}
							}
						}
						break;

					case "loadLibrary":
						{
							string? name = GetAttribute(currentContext, node, "name");
							string? failMsg = GetAttribute(currentContext, node, "failmsg", true, false);
							if (name != null)
							{
								string work = "\t\ttry\n" +
											"\t\t{\n" +
											"\t\t\tSystem.loadLibrary(\"" + name + "\");\n" +
											"\t\t}\n" +
											"\t\tcatch (java.lang.UnsatisfiedLinkError e)\n" +
											"\t\t{\n";
								if (failMsg != null)
								{
									work += "\t\t\tLog.debug(e.toString());\n";
									work += "\t\t\tLog.debug(\"" + failMsg + "\");\n";
								}
								_globalContext.StringVariables["Output"] += work + "\t\t}\n";
							}
						}
						break;

					case "setBool":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string value = GetAttribute(currentContext, node, "value", true, false, "false");
							if (result != null)
							{
								currentContext.BoolVariables[result] = StringToBool(value);
							}
						}
						break;

					case "setBoolEnvVarDefined":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? value = GetAttribute(currentContext, node, "value");
							if (result != null)
							{
								currentContext.BoolVariables[result] = (value != null && Environment.ExpandEnvironmentVariables(value).Length > 0);
							}
						}
						break;

					case "setBoolFrom":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string value = GetAttribute(currentContext, node, "value", true, false, "false");
							if (result != null)
							{
								value = ExpandVariables(currentContext, "$B(" + value + ")");
								currentContext.BoolVariables[result] = StringToBool(value);
							}
						}
						break;

					case "setBoolFromProperty":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? ini = GetAttribute(currentContext, node, "ini");
							string? section = GetAttribute(currentContext, node, "section");
							string? property = GetAttribute(currentContext, node, "property");
							string defaultVal = GetAttribute(currentContext, node, "default", true, false, "false");
							if (result != null && ini != null && section != null && property != null)
							{
								bool value = StringToBool(defaultVal);

								ConfigCacheIni_UPL configIni = GetConfigCacheIni_UPL(ini);
								if (configIni != null)
								{
									if (!configIni.GetBool(section, property, out value))
									{
										value = StringToBool(defaultVal);
									}
								}
								currentContext.BoolVariables[result] = value;
							}
						}
						break;

					case "setBoolFromPropertyContains":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? ini = GetAttribute(currentContext, node, "ini");
							string? section = GetAttribute(currentContext, node, "section");
							string? property = GetAttribute(currentContext, node, "property");
							string defaultVal = GetAttribute(currentContext, node, "default", true, false, "false");
							string contains = GetAttribute(currentContext, node, "contains", true, true, "");
							if (result != null && ini != null && section != null && property != null)
							{
								bool value = StringToBool(defaultVal);

								ConfigCacheIni_UPL configIni = GetConfigCacheIni_UPL(ini);
								if (configIni != null)
								{
									List<string>? stringList;
									if (configIni.GetArray(section, property, out stringList))
									{
										value = false;
										foreach (string entry in stringList)
										{
											if (entry.Equals(contains, StringComparison.Ordinal))
											{
												value = true;
												break;
											}
										}
									}
								}
								currentContext.BoolVariables[result] = value;
							}
						}
						break;

					case "setBoolContains":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "");
							string find = GetAttribute(currentContext, node, "find", true, false, "");
							if (result != null)
							{
								currentContext.BoolVariables[result] = source.Contains(find, StringComparison.Ordinal);
							}
						}
						break;

					case "setBoolStartsWith":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "");
							string find = GetAttribute(currentContext, node, "find", true, false, "");
							if (result != null)
							{
								currentContext.BoolVariables[result] = source.StartsWith(find, StringComparison.Ordinal);
							}
						}
						break;

					case "setBoolEndsWith":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "");
							string find = GetAttribute(currentContext, node, "find", true, false, "");
							if (result != null)
							{
								currentContext.BoolVariables[result] = source.EndsWith(find, StringComparison.Ordinal);
							}
						}
						break;

					case "setBoolNot":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "false");
							if (result != null)
							{
								currentContext.BoolVariables[result] = !StringToBool(source);
							}
						}
						break;

					case "setBoolAnd":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string arg1 = GetAttribute(currentContext, node, "arg1", true, false, "false");
							string arg2 = GetAttribute(currentContext, node, "arg2", true, false, "false");
							if (result != null)
							{
								currentContext.BoolVariables[result] = StringToBool(arg1) && StringToBool(arg2);
							}
						}
						break;

					case "setBoolOr":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string arg1 = GetAttribute(currentContext, node, "arg1", true, false, "false");
							string arg2 = GetAttribute(currentContext, node, "arg2", true, false, "false");
							if (result != null)
							{
								currentContext.BoolVariables[result] = StringToBool(arg1) || StringToBool(arg2);
							}
						}
						break;

					case "setBoolIsEqual":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string arg1 = GetAttribute(currentContext, node, "arg1", true, false, "");
							string arg2 = GetAttribute(currentContext, node, "arg2", true, false, "");
							if (result != null)
							{
								currentContext.BoolVariables[result] = arg1.Equals(arg2, StringComparison.Ordinal);
							}
						}
						break;

					case "setBoolIsLess":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? arg1 = GetAttribute(currentContext, node, "arg1", true, false);
							string? arg2 = GetAttribute(currentContext, node, "arg2", true, false);
							if (result != null)
							{
								currentContext.BoolVariables[result] = (StringToInt(currentContext, node, arg1) < StringToInt(currentContext, node, arg2));
							}
						}
						break;

					case "setBoolIsLessEqual":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? arg1 = GetAttribute(currentContext, node, "arg1", true, false);
							string? arg2 = GetAttribute(currentContext, node, "arg2", true, false);
							if (result != null)
							{
								currentContext.BoolVariables[result] = (StringToInt(currentContext, node, arg1) <= StringToInt(currentContext, node, arg2));
							}
						}
						break;

					case "setBoolIsGreater":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? arg1 = GetAttribute(currentContext, node, "arg1", true, false);
							string? arg2 = GetAttribute(currentContext, node, "arg2", true, false);
							if (result != null)
							{
								currentContext.BoolVariables[result] = (StringToInt(currentContext, node, arg1) > StringToInt(currentContext, node, arg2));
							}
						}
						break;

					case "setBoolIsGreaterEqual":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? arg1 = GetAttribute(currentContext, node, "arg1", true, false);
							string? arg2 = GetAttribute(currentContext, node, "arg2", true, false);
							if (result != null)
							{
								currentContext.BoolVariables[result] = (StringToInt(currentContext, node, arg1) >= StringToInt(currentContext, node, arg2));
							}
						}
						break;

					case "setBoolFileExists":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? filePath = GetAttribute(currentContext, node, "file");
							if (result != null && filePath != null)
							{
								currentContext.BoolVariables[result] = File.Exists(filePath);
							}
						}
						break;

					case "setInt":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string value = GetAttribute(currentContext, node, "value", true, false, "0");
							if (result != null)
							{
								currentContext.IntVariables[result] = StringToInt(currentContext, node, value);
							}
						}
						break;

					case "setIntFrom":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string value = GetAttribute(currentContext, node, "value", true, false, "0");
							if (result != null)
							{
								value = ExpandVariables(currentContext, "$I(" + value + ")");
								currentContext.IntVariables[result] = StringToInt(currentContext, node, value);
							}
						}
						break;

					case "setIntFromProperty":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? ini = GetAttribute(currentContext, node, "ini");
							string? section = GetAttribute(currentContext, node, "section");
							string? property = GetAttribute(currentContext, node, "property");
							string defaultVal = GetAttribute(currentContext, node, "default", true, false, "0");
							if (result != null && ini != null && section != null && property != null)
							{
								int defaultInt = StringToInt(currentContext, node, defaultVal);
								int value = defaultInt;

								ConfigCacheIni_UPL configIni = GetConfigCacheIni_UPL(ini);
								if (configIni != null)
								{
									if (!configIni.GetInt32(section, property, out value))
									{
										value = defaultInt;
									}
								}
								currentContext.IntVariables[result] = value;
							}
						}
						break;

					case "setIntFromPropertyArrayNum":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? ini = GetAttribute(currentContext, node, "ini");
							string? section = GetAttribute(currentContext, node, "section");
							string? property = GetAttribute(currentContext, node, "property");
							if (result != null && ini != null && section != null && property != null)
							{
								int value = 0;

								ConfigCacheIni_UPL configIni = GetConfigCacheIni_UPL(ini);
								if (configIni != null)
								{
									List<string>? stringList;
									if (configIni.GetArray(section, property, out stringList))
									{
										value = stringList.Count;
									}
								}
								currentContext.IntVariables[result] = value;
							}
						}
						break;

					case "setIntAdd":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string arg1 = GetAttribute(currentContext, node, "arg1", true, false, "0");
							string arg2 = GetAttribute(currentContext, node, "arg2", true, false, "0");
							if (result != null)
							{
								currentContext.IntVariables[result] = StringToInt(currentContext, node, arg1) + StringToInt(currentContext, node, arg2);
							}
						}
						break;

					case "setIntSubtract":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string arg1 = GetAttribute(currentContext, node, "arg1", true, false, "0");
							string arg2 = GetAttribute(currentContext, node, "arg2", true, false, "0");
							if (result != null)
							{
								currentContext.IntVariables[result] = StringToInt(currentContext, node, arg1) - StringToInt(currentContext, node, arg2);
							}
						}
						break;

					case "setIntMultiply":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string arg1 = GetAttribute(currentContext, node, "arg1", true, false, "1");
							string arg2 = GetAttribute(currentContext, node, "arg2", true, false, "1");
							if (result != null)
							{
								currentContext.IntVariables[result] = StringToInt(currentContext, node, arg1) * StringToInt(currentContext, node, arg2);
							}
						}
						break;

					case "setIntDivide":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string arg1 = GetAttribute(currentContext, node, "arg1", true, false, "1");
							string arg2 = GetAttribute(currentContext, node, "arg2", true, false, "1");
							if (result != null)
							{
								int denominator = StringToInt(currentContext, node, arg2);
								if (denominator == 0)
								{
									currentContext.IntVariables[result] = StringToInt(currentContext, node, arg1);
								}
								else
								{
									currentContext.IntVariables[result] = StringToInt(currentContext, node, arg1) / denominator;
								}
							}
						}
						break;

					case "setIntLength":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "");
							if (result != null)
							{
								currentContext.IntVariables[result] = source.Length;
							}
						}
						break;

					case "setIntFindString":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "");
							string find = GetAttribute(currentContext, node, "find", true, false, "");
							if (result != null)
							{
								currentContext.IntVariables[result] = source.IndexOf(find, StringComparison.Ordinal);
							}
						}
						break;

					case "setString":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string value = GetAttribute(currentContext, node, "value", true, false, "");
							if (result != null)
							{
								if (result == "Output")
								{
									_globalContext.StringVariables["Output"] = value;
								}
								else
								{
									currentContext.StringVariables[result] = value;
								}
							}
						}
						break;

					case "setStringFrom":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string value = GetAttribute(currentContext, node, "value", true, false, "0");
							if (result != null)
							{
								value = ExpandVariables(currentContext, "$S(" + value + ")");
								currentContext.StringVariables[result] = value;
							}
						}
						break;

					case "setStringFromEnvVar":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? value = GetAttribute(currentContext, node, "value");
							if (result != null && value != null)
							{
								currentContext.StringVariables[result] = Environment.ExpandEnvironmentVariables(value);
							}
						}
						break;

					case "setStringFromTag":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string tag = GetAttribute(currentContext, node, "tag", true, false, "$");
							if (result != null)
							{
								XElement? element = currentElement;
								if (tag.StartsWith('$'))
								{
									if (tag.Length > 1)
									{
										if (!currentContext.ElementVariables.TryGetValue(tag.Substring(1), out element))
										{
											if (!_globalContext.ElementVariables.TryGetValue(tag.Substring(1), out element))
											{
												_logger.LogWarning("Missing element variable '{Tag}' in '{Node}' (skipping instruction)", tag, TraceNodeString(currentContext, node));
												continue;
											}
										}
									}
								}
								currentContext.StringVariables[result] = element.Name.ToString();
							}
						}
						break;

					case "setStringFromAttribute":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? tag = GetAttribute(currentContext, node, "tag");
							string? name = GetAttribute(currentContext, node, "name");
							if (result != null && tag != null && name != null)
							{
								XElement? element = currentElement;
								if (tag.StartsWith('$'))
								{
									if (tag.Length > 1)
									{
										if (!currentContext.ElementVariables.TryGetValue(tag.Substring(1), out element))
										{
											if (!_globalContext.ElementVariables.TryGetValue(tag.Substring(1), out element))
											{
												_logger.LogWarning("Missing element variable '{Tag}' in '{Node}' (skipping instruction)", tag, TraceNodeString(currentContext, node));
												continue;
											}
										}
									}
								}

								XNamespace? xmlNameSpace = TrimNamespaceAliasFromName(ref name);
								XAttribute? attribute = element.Attribute(xmlNameSpace != null ? xmlNameSpace + name : name);

								currentContext.StringVariables[result] = (attribute != null) ? attribute.Value : "";
							}
						}
						break;

					case "setStringFromTagText":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string tag = GetAttribute(currentContext, node, "tag", true, false, "$");
							if (result != null)
							{
								XElement? element = currentElement;
								if (tag.StartsWith('$'))
								{
									if (tag.Length > 1)
									{
										if (!currentContext.ElementVariables.TryGetValue(tag.Substring(1), out element))
										{
											if (!_globalContext.ElementVariables.TryGetValue(tag.Substring(1), out element))
											{
												_logger.LogWarning("Missing element variable '{Tag}' in '{Node}' (skipping instruction)", tag, TraceNodeString(currentContext, node));
												continue;
											}
										}
									}
								}

								if (element.Value == null)
								{
									_logger.LogWarning("Expected text in element '{Element}' in '{Node}' but found none (skipping instruction)", element.Name.ToString(), TraceNodeString(currentContext, node));
									continue;
								}

								currentContext.StringVariables[result] = element.Value;
							}
						}
						break;

					case "setStringFromProperty":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? ini = GetAttribute(currentContext, node, "ini");
							string? section = GetAttribute(currentContext, node, "section");
							string? property = GetAttribute(currentContext, node, "property");
							string defaultVal = GetAttribute(currentContext, node, "default", true, false, "");
							if (result != null && ini != null && section != null && property != null)
							{
								string value = defaultVal;

								ConfigCacheIni_UPL configIni = GetConfigCacheIni_UPL(ini);
								if (configIni != null)
								{
									if (!configIni.GetString(section, property, out value))
									{
										// If the string was not found in the config, Value will have been set to an empty string
										// Set it back to the DefaultVal
										value = defaultVal;
									}
								}
								if (result == "Output")
								{
									_globalContext.StringVariables["Output"] = value;
								}
								else
								{
									currentContext.StringVariables[result] = value;
								}
							}
						}
						break;

					case "setStringFromPropertyArray":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? ini = GetAttribute(currentContext, node, "ini");
							string? section = GetAttribute(currentContext, node, "section");
							string? property = GetAttribute(currentContext, node, "property");
							string? indexStr = GetAttribute(currentContext, node, "index", true);
							string defaultVal = GetAttribute(currentContext, node, "default", true, false, "");
							if (result != null && ini != null && section != null && property != null && indexStr != null)
							{
								string value = defaultVal;

								ConfigCacheIni_UPL configIni = GetConfigCacheIni_UPL(ini);
								if (configIni != null)
								{
									List<string>? stringList;
									if (configIni.GetArray(section, property, out stringList))
									{
										int index = StringToInt(currentContext, node, indexStr);
										if (index >= 0 && index < stringList.Count)
										{
											value = stringList.ElementAt(index);
										}
									}
								}
								if (result == "Output")
								{
									_globalContext.StringVariables["Output"] = value;
								}
								else
								{
									currentContext.StringVariables[result] = value;
								}
							}
						}
						break;

					case "setStringAdd":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string arg1 = GetAttribute(currentContext, node, "arg1", true, false, "");
							string arg2 = GetAttribute(currentContext, node, "arg2", true, false, "");
							if (result != null)
							{
								string value = arg1 + arg2;
								if (result == "Output")
								{
									_globalContext.StringVariables["Output"] = value;
								}
								else
								{
									currentContext.StringVariables[result] = value;
								}
							}
						}
						break;

					case "setStringSubstring":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "");
							string start = GetAttribute(currentContext, node, "start", true, false, "0");
							string length = GetAttribute(currentContext, node, "length", true, false, "0");
							if (result != null && source != null)
							{
								int index = StringToInt(currentContext, node, start);
								int count = StringToInt(currentContext, node, length);
								index = (index < 0) ? 0 : (index > source.Length) ? source.Length : index;
								count = (index + count > source.Length) ? source.Length - index : count;
								string value = source.Substring(index, count);
								if (result == "Output")
								{
									_globalContext.StringVariables["Output"] = value;
								}
								else
								{
									currentContext.StringVariables[result] = value;
								}
							}
						}
						break;

					case "setStringSubstringAfterFind":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "");
							string find = GetAttribute(currentContext, node, "find", true, false, "");
							string length = GetAttribute(currentContext, node, "length", true, false, "-1");
							string defaultVal = GetAttribute(currentContext, node, "default", true, false, "");
							if (result != null)
							{
								string value = defaultVal;
								int index = source.IndexOf(find, StringComparison.Ordinal);
								if (index != -1)
								{
									index += find.Length;
									int count = StringToInt(currentContext, node, length);
									count = count == -1 || (index + count > source.Length) ? source.Length - index : count;
									value = source.Substring(index, count);
								}
								if (result == "Output")
								{
									_globalContext.StringVariables["Output"] = value;
								}
								else
								{
									currentContext.StringVariables[result] = value;
								}
							}
						}
						break;

					case "setStringReplace":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "");
							string? find = GetAttribute(currentContext, node, "find");
							string with = GetAttribute(currentContext, node, "with", true, false, "");
							if (result != null && find != null)
							{
								string value = source.Replace(find, with, StringComparison.Ordinal);
								if (result == "Output")
								{
									_globalContext.StringVariables["Output"] = value;
								}
								else
								{
									currentContext.StringVariables[result] = value;
								}
							}
						}
						break;

					case "setStringToLower":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "");
							if (result != null)
							{
#pragma warning disable CA1308 // Normalize strings to uppercase - specifically implementing a method of lowercasing a string
								string value = source.ToLowerInvariant();
#pragma warning restore CA1308
								if (result == "Output")
								{
									_globalContext.StringVariables["Output"] = value;
								}
								else
								{
									currentContext.StringVariables[result] = value;
								}
							}
						}
						break;

					case "setStringToUpper":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string source = GetAttribute(currentContext, node, "source", true, false, "");
							if (result != null)
							{
								string value = source.ToUpperInvariant();
								if (result == "Output")
								{
									_globalContext.StringVariables["Output"] = value;
								}
								else
								{
									currentContext.StringVariables[result] = value;
								}
							}
						}
						break;

					case "setElement":
						{
							string? result = GetAttribute(currentContext, node, "result");
							string? value = GetAttribute(currentContext, node, "value", true, false);
							string? text = GetAttribute(currentContext, node, "text", true, false);
							string? parse = GetAttribute(currentContext, node, "xml", true, false);
							if (result != null)
							{
								if (value != null)
								{
									XNamespace? xmlNameSpace = TrimNamespaceAliasFromName(ref value);
									XElement newElement = new(xmlNameSpace != null ? xmlNameSpace + value : value);
									if (text != null)
									{
										newElement.Value = text;
									}
									currentContext.ElementVariables[result] = newElement;
								}
								else if (parse != null)
								{
									try
									{
										currentContext.ElementVariables[result] = XElement.Parse(parse);
									}
									catch (Exception e)
									{
										_logger.LogError(e, "XML parsing {Parse} failed! {Ex} (skipping instruction)", parse, e);
									}
								}
							}
						}
						break;

					case "addNamespace":
						{
							// Namespaces are written to the root manifest element before any later section runs.
							if (nodeName != "init")
							{
								_logger.LogWarning("addNamespace is only supported in the init section, found in '{Section}' in '{Node}' (skipping instruction)", nodeName, TraceNodeString(currentContext, node));
								break;
							}

							string? name = GetAttribute(currentContext, node, "name");
							string? url = GetAttribute(currentContext, node, "url");
							if (name != null && url != null)
							{
								// Redefining a name would change what it resolves to for every other plugin.
								if (_xmlNameSpaceAliases.TryGetValue(name, out XNamespace? existingNamespace) && existingNamespace.NamespaceName != url)
								{
									_logger.LogWarning("Namespace '{Name}' is already defined as '{Url}' in '{Node}' (skipping instruction)", name, existingNamespace.NamespaceName, TraceNodeString(currentContext, node));
								}
								else
								{
									_xmlNameSpaceAliases[name] = url;
								}
							}
						}
						break;

					default:
						_logger.LogWarning("Unknown command: {Name}", node.Name);
						break;
				}
			}

			return _globalContext.StringVariables["Output"];
		}

		public void Init(IEnumerable<string> architectures, bool distribution, string engineDirectory, string buildDirectory, string projectDirectory, string configuration, bool isEmbedded,
			bool perArchBuildDir = false, Dictionary<string, string>? archRemapping = null, IReadOnlyList<DirectoryReference>? configPluginDirectories = null)
		{
			_configPluginDirectories = configPluginDirectories ?? [];

			_globalContext.BoolVariables["Distribution"] = distribution;
			_globalContext.BoolVariables["IsEmbedded"] = isEmbedded;
			_globalContext.StringVariables["Configuration"] = configuration;

			_globalContext.StringVariables["EngineDir"] = engineDirectory.Replace("\\", "/", StringComparison.Ordinal);
			_globalContext.StringVariables["BuildDir"] = buildDirectory.Replace("\\", "/", StringComparison.Ordinal);
			_globalContext.StringVariables["ProjectDir"] = projectDirectory.Replace("\\", "/", StringComparison.Ordinal);

			ReadOnlyBuildVersion version = ReadOnlyBuildVersion.Current;
			_globalContext.IntVariables["EngineMajorVersion"] = version.MajorVersion;
			_globalContext.IntVariables["EngineMinorVersion"] = version.MinorVersion;
			_globalContext.IntVariables["EnginePatchVersion"] = version.PatchVersion;
			_globalContext.IntVariables["EngineChangelist"] = version.Changelist;
			_globalContext.StringVariables["EngineVersion"] = version.MajorVersion.ToString() + "." + version.MinorVersion.ToString() + "." + version.PatchVersion.ToString();
			_globalContext.StringVariables["EngineBranchName"] = version.BranchName ?? "";

			if (_globalContext.StringVariables["EngineDir"].Length < 1)
			{
				_globalContext.StringVariables["EngineDir"] = "./";
			}
			if (_globalContext.StringVariables["BuildDir"].Length < 1)
			{
				_globalContext.StringVariables["BuildDir"] = "./";
			}
			if (_globalContext.StringVariables["ProjectDir"].Length < 1)
			{
				_globalContext.StringVariables["ProjectDir"] = "./";
			}

			_globalContext.StringVariables["AbsEngineDir"] = Path.GetFullPath(_globalContext.StringVariables["EngineDir"]).Replace("\\", "/", StringComparison.Ordinal);
			_globalContext.StringVariables["AbsBuildDir"] = Path.GetFullPath(_globalContext.StringVariables["BuildDir"]).Replace("\\", "/", StringComparison.Ordinal);
			_globalContext.StringVariables["AbsProjectDir"] = Path.GetFullPath(_globalContext.StringVariables["ProjectDir"]).Replace("\\", "/", StringComparison.Ordinal);

			foreach (string arch in architectures)
			{
				if (perArchBuildDir)
				{
					string activeArch = arch;
					if (archRemapping != null && archRemapping.TryGetValue(activeArch, out string? value))
					{
						activeArch = value;
					}
					string archBuildDirectory = Path.Combine(_globalContext.StringVariables["BuildDir"], activeArch.Replace("-", "_", StringComparison.Ordinal));
					string archBuildDir = archBuildDirectory.Replace("\\", "/", StringComparison.Ordinal);
					string archAbsBuildDir = Path.GetFullPath(archBuildDir).Replace("\\", "/", StringComparison.Ordinal);

					// add it to all the architecture contexts (overrides global context)
					for (int index = 1; index <= _contextIndex; index++)
					{
						UPLContext archContext = _contexts[arch + "_" + index];
						archContext.StringVariables["BuildDir"] = archBuildDir;
						archContext.StringVariables["AbsBuildDir"] = archAbsBuildDir;
					}
				}

				_logger.LogInformation("UPL Init: {Arch}", arch);
				ProcessPluginNode(arch, "init", "");
			}

			if (s_globalTrace)
			{
				_logger.LogInformation("\nVariables:\n{Variables}", DumpVariables());
			}
		}

		public void SetGlobalContextVariable(string variableName, bool value)
		{
			if (variableName != null)
			{
				_globalContext.BoolVariables[variableName] = value;
			}
		}

		public void SetGlobalContextVariable(string variableName, int value)
		{
			if (variableName != null)
			{
				_globalContext.IntVariables[variableName] = value;
			}
		}

		public void SetGlobalContextVariable(string variableName, string value)
		{
			if (variableName != null && value != null)
			{
				_globalContext.StringVariables[variableName] = value;
			}
		}
	}

	/// <summary>
	/// Equivalent of FConfigCacheIni_UPL. Parses ini files.  This version reads ALL sections since ConfigCacheIni_UPL does NOT
	/// </summary>
	class ConfigCacheIni_UPL
	{
		/// <summary>
		/// Exception when parsing ini files
		/// </summary>
		public class IniParsingException : Exception
		{
			public IniParsingException(string message)
				: base(message)
			{ }
			public IniParsingException(string format, params object[] args)
				: base(String.Format(format, args))
			{ }
		}

		/// <summary>
		/// command class for being able to create config caches over and over without needing to read the ini files
		/// </summary>
		public class Command
		{
			public string? TrimmedLine;
		}

		class SectionCommand : Command
		{
			public FileReference? Filename;
			public int LineIndex;
		}

		class KeyValueCommand : Command
		{
			public string? Key;
			public string? Value;
			public ParseAction LastAction;
		}

		// cached ini files
		static readonly Dictionary<string, List<Command>> s_fileCache = [];
		static readonly Dictionary<string, ConfigCacheIni_UPL> s_iniCache = [];

		// static creation functions for ini files
		public static ConfigCacheIni_UPL CreateConfigCacheIni_UPL(UnrealTargetPlatform platform, string baseIniName, DirectoryReference? projectDirectory, ILogger logger, DirectoryReference? engineDirectory = null, IReadOnlyList<DirectoryReference>? additionalPluginDirs = null)
		{
			if (engineDirectory == null)
			{
				engineDirectory = Unreal.EngineDirectory;
			}

			// build the new ini and cache it for later re-use
			string key = ConfigHierarchy.GetIniPlatformName(platform) + baseIniName + engineDirectory.FullName + (projectDirectory != null ? projectDirectory.FullName : "")
				+ (additionalPluginDirs != null ? String.Join(";", additionalPluginDirs.Select(x => x.FullName)) : "");
			if (!s_iniCache.TryGetValue(key, out ConfigCacheIni_UPL? value))
			{
				value = new ConfigCacheIni_UPL(platform, baseIniName, projectDirectory, logger, additionalPluginDirs);
				s_iniCache.Add(key, value);
			}
			return value;
		}

		/// <summary>
		/// List of values (or a single value)
		/// </summary>
		public class IniValues : List<string>
		{
			public IniValues()
			{
			}
			public IniValues(IniValues other)
				: base(other)
			{
			}
			public override string ToString()
			{
				return String.Join(",", ToArray());
			}
		}

		/// <summary>
		/// Ini section (map of keys and values)
		/// </summary>
		public class IniSection : Dictionary<string, IniValues>
		{
			public IniSection()
				: base(StringComparer.InvariantCultureIgnoreCase)
			{ }
			public IniSection(IniSection other)
				: this()
			{
				foreach (KeyValuePair<string, IniValues> pair in other)
				{
					Add(pair.Key, [.. pair.Value]);
				}
			}
			public override string ToString()
			{
				return "IniSection";
			}
		}

		/// <summary>
		/// True if we are loading a hierarchy of config files that should be merged together
		/// </summary>
		readonly bool _isMergingConfigs = false;

		/// <summary>
		/// All sections parsed from ini file
		/// </summary>
		readonly Dictionary<string, IniSection> _sections;

		private ConfigCacheIni_UPL()
		{
			_sections = new Dictionary<string, IniSection>(StringComparer.InvariantCultureIgnoreCase);
		}

		/// <summary>
		/// Constructor. Parses a single ini file. No Platform settings, no engine hierarchy. Do not use this with ini files that have hierarchy!
		/// </summary>
		/// <param name="filename">The ini file to load</param>
		/// <param name="logger"></param>
		public ConfigCacheIni_UPL(FileReference filename, ILogger logger) : this()
		{
			_isMergingConfigs = false;
			ParseIniFile(filename, logger);
		}

		/// <summary>
		/// Constructor. Parses ini hierarchy for the specified project.  No Platform settings.
		/// </summary>
		/// <param name="baseIniName">Ini name (Engine, Editor, etc)</param>
		/// <param name="projectDirectory">Project path</param>
		/// <param name="logger">Logger for </param>
		public ConfigCacheIni_UPL(string baseIniName, string? projectDirectory, ILogger logger)
			: this(BuildHostPlatform.Current.Platform, baseIniName, projectDirectory, logger)
		{
		}

		/// <summary>
		/// Constructor. Parses ini hierarchy for the specified project.  No Platform settings.
		/// </summary>
		/// <param name="baseIniName">Ini name (Engine, Editor, etc)</param>
		/// <param name="projectDirectory">Project path</param>
		/// <param name="logger">Logger for output</param>
		public ConfigCacheIni_UPL(string baseIniName, DirectoryReference projectDirectory, ILogger logger)
			: this(BuildHostPlatform.Current.Platform, baseIniName, projectDirectory, logger)
		{
		}

		/// <summary>
		/// Constructor. Parses ini hierarchy for the specified platform and project.
		/// </summary>
		/// <param name="projectDirectory">Project path</param>
		/// <param name="platform">Target platform</param>
		/// <param name="baseIniName">Ini name (Engine, Editor, etc)</param>
		/// <param name="logger"></param>
		public ConfigCacheIni_UPL(UnrealTargetPlatform platform, string baseIniName, string? projectDirectory, ILogger logger)
			: this(platform, baseIniName, projectDirectory == null ? null : new DirectoryReference(projectDirectory), logger)
		{
		}

		/// <summary>
		/// Constructor. Parses ini hierarchy for the specified platform and project.
		/// </summary>
		/// <param name="projectDirectory">Project path</param>
		/// <param name="platform">Target platform</param>
		/// <param name="baseIniName">Ini name (Engine, Editor, etc)</param>
		/// <param name="logger"></param>
		/// <param name="additionalPluginDirs">Plugins whose config is layered over the project config</param>
		public ConfigCacheIni_UPL(UnrealTargetPlatform platform, string baseIniName, DirectoryReference? projectDirectory, ILogger logger, IReadOnlyList<DirectoryReference>? additionalPluginDirs = null) : this()
		{
			_isMergingConfigs = true;

			foreach (FileReference iniFileName in EnumerateConfigFileLocations(platform, baseIniName, projectDirectory, additionalPluginDirs))
			{
				if (FileReference.Exists(iniFileName))
				{
					ParseIniFile(iniFileName, logger);
				}
			}
		}

		/// <summary>
		/// Finds a section in INI
		/// </summary>
		/// <param name="sectionName"></param>
		/// <returns>Found section or null</returns>
		public IniSection? FindSection(string sectionName)
		{
			IniSection? section;
			_sections.TryGetValue(sectionName, out section);
			return section;
		}

		/// <summary>
		/// Finds values associated with the specified key (does not copy the list)
		/// </summary>
		private bool GetList(string sectionName, string key, [NotNullWhen(true)] out IniValues? value)
		{
			value = null;

			IniSection? section = FindSection(sectionName);
			if (section == null)
			{
				return false;
			}

			if (section.TryGetValue(key, out value) && value != null)
			{
				return true;
			}

			return false;
		}

		/// <summary>
		/// Gets all values associated with the specified key
		/// </summary>
		/// <param name="sectionName">Section where the key is located</param>
		/// <param name="key">Key name</param>
		/// <param name="value">Copy of the list containing all values associated with the specified key</param>
		/// <returns>True if the key exists</returns>
		public bool GetArray(string sectionName, string key, [NotNullWhen(true)] out List<string>? value)
		{
			value = null;
			if (GetList(sectionName, key, out IniValues? valueList) && valueList != null)
			{
				value = [.. valueList];
				return true;
			}
			return false;
		}

		/// <summary>
		/// Gets a single string value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="key">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetString(string sectionName, string key, out string value)
		{
			value = String.Empty;
			IniValues? valueList;
			bool result = GetList(sectionName, key, out valueList);
			if (result && valueList != null && valueList.Count > 0)
			{
				value = valueList[0];
				result = true;
			}
			else
			{
				result = false;
			}
			return result;
		}

		/// <summary>
		/// Gets a single bool value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="key">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetBool(string sectionName, string key, out bool value)
		{
			value = false;
			string textValue;
			bool result = GetString(sectionName, key, out textValue);
			if (result)
			{
				// C# Boolean type expects "False" or "True" but since we're not case sensitive, we need to suppor that manually
				if (String.Equals(textValue, "true", StringComparison.OrdinalIgnoreCase) || String.Equals(textValue, "1", StringComparison.Ordinal))
				{
					value = true;
				}
				else if (String.Equals(textValue, "false", StringComparison.OrdinalIgnoreCase) || String.Equals(textValue, "0", StringComparison.Ordinal))
				{
					value = false;
				}
				else
				{
					// Failed to parse
					result = false;
				}
			}
			return result;
		}

		/// <summary>
		/// Gets a single Int32 value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="key">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetInt32(string sectionName, string key, out int value)
		{
			value = 0;
			string textValue;
			bool result = GetString(sectionName, key, out textValue);
			if (result)
			{
				result = Int32.TryParse(textValue, out value);
			}
			return result;
		}

		/// <summary>
		/// Gets a single GUID value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="key">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetGUID(string sectionName, string key, out Guid value)
		{
			value = Guid.Empty;
			string textValue;
			bool result = GetString(sectionName, key, out textValue);
			if (result)
			{
				string hexString = "";
				if (textValue.Contains("A=", StringComparison.Ordinal) && textValue.Contains("B=", StringComparison.Ordinal) && textValue.Contains("C=", StringComparison.Ordinal) && textValue.Contains("D=", StringComparison.Ordinal))
				{
					char[] separators = ['(', ')', '=', ',', ' ', 'A', 'B', 'C', 'D'];
					string[] componentValues = textValue.Split(separators, StringSplitOptions.RemoveEmptyEntries);
					if (componentValues.Length == 4)
					{
						for (int componentIndex = 0; componentIndex < 4; componentIndex++)
						{
							int integerValue;
							result &= Int32.TryParse(componentValues[componentIndex], out integerValue);
							hexString += integerValue.ToString("X8");
						}
					}
				}
				else
				{
					hexString = textValue;
				}

				try
				{
					value = Guid.ParseExact(hexString, "N");
					result = true;
				}
				catch (Exception)
				{
					result = false;
				}
			}
			return result;
		}

		/// <summary>
		/// Gets a single float value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="key">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetSingle(string sectionName, string key, out float value)
		{
			value = 0.0f;
			string textValue;
			bool result = GetString(sectionName, key, out textValue);
			if (result)
			{
				result = Single.TryParse(textValue, out value);
			}
			return result;
		}

		/// <summary>
		/// Gets a single double value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="key">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetDouble(string sectionName, string key, out double value)
		{
			value = 0.0;
			string textValue;
			bool result = GetString(sectionName, key, out textValue);
			if (result)
			{
				result = Double.TryParse(textValue, out value);
			}
			return result;
		}

		private static bool ExtractPath(string source, out string path)
		{
			int start = source.IndexOf('"', StringComparison.Ordinal);
			int end = source.LastIndexOf('"');
			if (start != 1 && end != -1 && start < end)
			{
				++start;
				path = source.Substring(start, end - start);
				return true;
			}
			else
			{
				path = "";
			}

			return false;
		}

		public bool GetPath(string sectionName, string key, out string value)
		{
			string temp;
			if (GetString(sectionName, key, out temp))
			{
				return ExtractPath(temp, out value);
			}
			else
			{
				value = "";
			}

			return false;
		}

		/// <summary>
		/// List of actions that can be performed on a single line from ini file
		/// </summary>
		enum ParseAction
		{
			None,
			New,
			Add,
			Remove
		}

		/// <summary>
		/// Checks what action should be performed on a single line from ini file
		/// </summary>
		private ParseAction GetActionForLine(ref string line)
		{
			if (String.IsNullOrEmpty(line) || line.StartsWith(';') || line.StartsWith("//", StringComparison.Ordinal))
			{
				return ParseAction.None;
			}
			else if (line.StartsWith('-'))
			{
				line = line.Substring(1).TrimStart();
				return ParseAction.Remove;
			}
			else if (line.StartsWith('+'))
			{
				line = line.Substring(1).TrimStart();
				return ParseAction.Add;
			}
			else
			{
				// We use Add rather than New when we're not merging config files together in order 
				// to mimic the behavior of the C++ config cache when loading a single file
				return (_isMergingConfigs) ? ParseAction.New : ParseAction.Add;
			}
		}

		/// <summary>
		/// Loads and parses ini file.
		/// </summary>
		public void ParseIniFile(FileReference filename, ILogger logger)
		{
			string[]? iniLines = null;
			List<Command>? commands = null;
			if (!s_fileCache.TryGetValue(filename.FullName, out List<Command>? value))
			{
				try
				{
					iniLines = File.ReadAllLines(filename.FullName);
					commands = [];
					s_fileCache.Add(filename.FullName, commands);
				}
				catch (Exception ex)
				{
					logger.LogInformation("Error reading ini file: {Filename} Exception: {Ex}", filename, ex.Message);
				}
			}
			else
			{
				commands = value;
			}
			if (iniLines != null && commands != null)
			{
				IniSection? currentSection = null;

				// Line Index for exceptions
				int lineIndex = 1;
				bool multiLine = false;
				string singleValue = "";
				string key = "";
				ParseAction lastAction = ParseAction.None;

				// Parse each line
				foreach (string line in iniLines)
				{
					string trimmedLine = line.Trim();
					// Multiline value support
					bool wasMultiLine = multiLine;
					multiLine = trimmedLine.EndsWith('\\');
					if (multiLine)
					{
						trimmedLine = trimmedLine.Substring(0, trimmedLine.Length - 1).TrimEnd();
					}
					if (!wasMultiLine)
					{
						if (trimmedLine.StartsWith('['))
						{
							currentSection = FindOrAddSection(trimmedLine, filename, lineIndex);
							lastAction = ParseAction.None;
							if (currentSection != null)
							{
								SectionCommand command = new();
								command.Filename = filename;
								command.LineIndex = lineIndex;
								command.TrimmedLine = trimmedLine;
								commands.Add(command);
							}
						}
						else
						{
							if (lastAction != ParseAction.None)
							{
								throw new IniParsingException("Parsing new key/value pair when the previous one has not yet been processed ({0}, {1}) in {2}, line {3}: {4}", key, singleValue, filename, lineIndex, trimmedLine);
							}
							// Check if the line is empty or a comment, also remove any +/- markers
							lastAction = GetActionForLine(ref trimmedLine);
							if (lastAction != ParseAction.None)
							{
								/*								if (CurrentSection == null)
																{
																	throw new IniParsingException("Trying to parse key/value pair that doesn't belong to any section in {0}, line {1}: {2}", Filename, LineIndex, TrimmedLine);
																}*/
								ParseKeyValuePair(trimmedLine, filename, lineIndex, out key, out singleValue);
							}
						}
					}
					if (wasMultiLine)
					{
						singleValue += trimmedLine;
					}
					if (!multiLine && lastAction != ParseAction.None && currentSection != null)
					{
						ProcessKeyValuePair(currentSection, key, singleValue, lastAction);
						KeyValueCommand command = new();
						command.Key = key;
						command.Value = singleValue;
						command.LastAction = lastAction;
						commands.Add(command);
						lastAction = ParseAction.None;
						singleValue = "";
						key = "";
					}
					else if (currentSection == null)
					{
						lastAction = ParseAction.None;
					}
					lineIndex++;
				}
			}
			else if (commands != null)
			{
				IniSection? currentSection = null;

				// run each command
				for (int idx = 0; idx < commands.Count; ++idx)
				{
					Command command = commands[idx];
					if (command is SectionCommand sectionCommand)
					{
						currentSection = FindOrAddSection(sectionCommand.TrimmedLine!, sectionCommand.Filename!, sectionCommand.LineIndex);
					}
					else if (command is KeyValueCommand keyValueCommand)
					{
						ProcessKeyValuePair(currentSection!, keyValueCommand.Key!, keyValueCommand.Value!, keyValueCommand.LastAction);
					}
				}
			}
		}

		/// <summary>
		/// Splits a line into key and value
		/// </summary>
		private static void ParseKeyValuePair(string trimmedLine, FileReference filename, int lineIndex, out string key, out string value)
		{
			int assignIndex = trimmedLine.IndexOf('=', StringComparison.Ordinal);
			if (assignIndex < 0)
			{
				throw new IniParsingException("Failed to find value when parsing {0}, line {1}: {2}", filename, lineIndex, trimmedLine);
			}
			key = trimmedLine.Substring(0, assignIndex).Trim();
			if (String.IsNullOrEmpty(key))
			{
				throw new IniParsingException("Empty key when parsing {0}, line {1}: {2}", filename, lineIndex, trimmedLine);
			}
			value = trimmedLine.Substring(assignIndex + 1).Trim();
			if (value.StartsWith('\"'))
			{
				// Remove quotes
				int quoteEnd = value.LastIndexOf('\"');
				if (quoteEnd == 0)
				{
					throw new IniParsingException("Mismatched quotes when parsing {0}, line {1}: {2}", filename, lineIndex, trimmedLine);
				}
				value = value.Substring(1, value.Length - 2);
			}
		}

		/// <summary>
		/// Processes parsed key/value pair
		/// </summary>
		private static void ProcessKeyValuePair(IniSection currentSection, string key, string singleValue, ParseAction action)
		{
			switch (action)
			{
				case ParseAction.New:
					{
						// New/replace
						IniValues? value;
						if (currentSection.TryGetValue(key, out value) == false)
						{
							value = [];
							currentSection.Add(key, value);
						}
						value.Clear();
						value.Add(singleValue);
					}
					break;
				case ParseAction.Add:
					{
						IniValues? value;
						if (currentSection.TryGetValue(key, out value) == false)
						{
							value = [];
							currentSection.Add(key, value);
						}
						value.Add(singleValue);
					}
					break;
				case ParseAction.Remove:
					{
						IniValues? value;
						if (currentSection.TryGetValue(key, out value))
						{
							int existingIndex = value.FindIndex(x => (String.Equals(singleValue, x, StringComparison.OrdinalIgnoreCase)));
							if (existingIndex >= 0)
							{
								value.RemoveAt(existingIndex);
							}
						}
					}
					break;
			}
		}

		/// <summary>
		/// Finds an existing section or adds a new one
		/// </summary>
		private IniSection FindOrAddSection(string trimmedLine, FileReference filename, int lineIndex)
		{
			int sectionEndIndex = trimmedLine.IndexOf(']', StringComparison.Ordinal);
			if (sectionEndIndex < 1)
			{
				throw new IniParsingException("Mismatched brackets when parsing section name in {0}, line {1}: {2}", filename, lineIndex, trimmedLine);
			}

			// comment could follow the ] but will just be trimmed out
			string sectionName = trimmedLine.Substring(1, sectionEndIndex - 1);
			if (String.IsNullOrEmpty(sectionName))
			{
				throw new IniParsingException("Empty section name when parsing {0}, line {1}: {2}", filename, lineIndex, trimmedLine);
			}
			{
				IniSection? currentSection;
				if (_sections.TryGetValue(sectionName, out currentSection) == false)
				{
					currentSection = [];
					_sections.Add(sectionName, currentSection);
				}
				return currentSection;
			}
		}

		/// <summary>
		/// Returns the ordered list of INI files that should be merged for the given
		/// platform + project, matching the hierarchy used by C# build code
		/// (ConfigHierarchy / ConfigCache). This keeps UPL and C# readers in agreement
		/// on which files override which — including platform Base*.ini, Generated*.ini,
		/// Custom/{CUSTOMCONFIG}/*.ini, LimitedAccess restricted layers, platform
		/// extensions ({EXTENGINE}/{EXTPROJECT}) and the DataDrivenPlatformInfo
		/// IniParentChain.
		/// </summary>
		static IEnumerable<FileReference> EnumerateConfigFileLocations(UnrealTargetPlatform platform, string baseIniName, DirectoryReference? projectDirectory, IReadOnlyList<DirectoryReference>? additionalPluginDirs)
		{
			ConfigHierarchyType type = Enum.Parse<ConfigHierarchyType>(baseIniName, ignoreCase: true);
			return ConfigHierarchy.EnumerateConfigFileLocations(type, projectDirectory, platform, customConfig: String.Empty, includePluginsForTargetType: null, additionalPluginDirs);
		}
	}
}
