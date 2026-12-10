// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a task that runs ASDTool uploadpsdbs.
	/// </summary>
	public class PublishAsdPsdbsTaskParameters
	{
		/// <summary>
		/// Path to the .uproject. The PSDB directory is derived from its directory.
		/// </summary>
		[TaskParameter]
		public string Project { get; set; }

		/// <summary>
		/// S3 bucket name.
		/// </summary>
		[TaskParameter]
		public string Bucket { get; set; }

		/// <summary>
		/// ASDBuild.json from the source SODB. Publishes to the path embedded in the original client build, in its layout
		/// (AsdBuildInfo.PerLibrary).
		/// </summary>
		[TaskParameter]
		public string BuildInfoFile { get; set; }

		/// <summary>
		/// AWS region.
		/// </summary>
		[TaskParameter]
		public string Region { get; set; }

		/// <summary>
		/// AWS credentials file.
		/// </summary>
		[TaskParameter]
		public string CredentialsFile { get; set; }

		/// <summary>
		/// AWS credentials profile.
		/// </summary>
		[TaskParameter]
		public string CredentialsProfile { get; set; }
	}

	/// <summary>
	/// Runs ASDTool uploadpsdbs through AsdToolUtils.
	/// </summary>
	[TaskElement("PublishAsdPsdbs", typeof(PublishAsdPsdbsTaskParameters))]
	public class PublishAsdPsdbsTask : BgTaskImpl
	{
		readonly PublishAsdPsdbsTaskParameters _parameters;

		/// <summary>
		/// Construct a PublishAsdPsdbs task.
		/// </summary>
		/// <param name="parameters">Parameters for this task</param>
		public PublishAsdPsdbsTask(PublishAsdPsdbsTaskParameters parameters)
		{
			_parameters = parameters;
		}

		/// <inheritdoc/>
		public override Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			AsdBuildInfo buildInfo = AsdBuildInfo.Read(ResolveFile(_parameters.BuildInfoFile));
			AsdToolUtils.UploadPsdbs(
				ResolveFile(_parameters.Project),
				_parameters.Bucket,
				buildInfo.UploadPath,
				_parameters.Region,
				_parameters.CredentialsFile,
				_parameters.CredentialsProfile,
				perLibrary: buildInfo.PerLibrary);

			return Task.CompletedTask;
		}

		/// <inheritdoc/>
		public override void Write(XmlWriter writer)
		{
			Write(writer, _parameters);
		}

		/// <inheritdoc/>
		public override IEnumerable<string> FindConsumedTagNames()
		{
			yield break;
		}

		/// <inheritdoc/>
		public override IEnumerable<string> FindProducedTagNames()
		{
			yield break;
		}
	}
}
