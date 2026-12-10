// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Net;
using HordeServer.Streams;
using HordeServer.Users;
using Microsoft.Extensions.Hosting;

namespace HordeServer.Issues.External
{
	/// <summary>
	/// External issue tracking project
	/// </summary>
	public interface IExternalIssueProject
	{
		/// <summary>
		/// Project key
		/// </summary>
		string Key { get; }

		/// <summary>
		/// Project name
		/// </summary>
		string Name { get; }

		/// <summary>
		/// Project id
		/// </summary>
		string Id { get; }

		/// <summary>
		/// component id => name
		/// </summary>
		Dictionary<string, string> Components { get; }

		/// <summary>
		/// // IssueType id => name
		/// </summary>
		Dictionary<string, string> IssueTypes { get; }
	}

	/// <summary>
	/// Interface for an external issue tracking service
	/// </summary>
	public interface IExternalIssueService : IHostedService
	{
		/// <summary>
		/// Gets the URL for an issue from a key
		/// </summary>
		/// <param name="key">Key for the issue</param>
		/// <returns>Url to the issue</returns>
		string? GetIssueUrl(string key);

		/// <summary>
		/// Get issues associated with provided keys
		/// </summary>
		/// <param name="keys"></param>
		/// <param name="cancellationToken"></param>
		/// <returns></returns>
		Task<List<IExternalIssue>> GetIssuesAsync(string[] keys, CancellationToken cancellationToken);

		/// <summary>
		/// Create and link an external issue
		/// </summary>		
		/// <param name="user"></param>
		/// <param name="externalIssueUser"></param>
		/// <param name="issueId"></param>
		/// <param name="summary"></param>
		/// <param name="projectId"></param>
		/// <param name="componentId"></param>
		/// <param name="issueType"></param>
		/// <param name="description"></param>
		/// <param name="hordeIssueLink"></param>
		/// <param name="cancellationToken"></param>
		Task<(string? key, string? url)> CreateIssueAsync(IUser user, string? externalIssueUser, int issueId, string summary, string projectId, string componentId, string issueType, string? description, string? hordeIssueLink, CancellationToken cancellationToken);

		/// <summary>
		/// Create an external issue that is not linked to a specific Horde build issue (e.g. a test automation issue)
		/// </summary>
		/// <param name="user"></param>
		/// <param name="externalIssueUser"></param>
		/// <param name="summary"></param>
		/// <param name="projectId"></param>
		/// <param name="componentId"></param>
		/// <param name="issueType"></param>
		/// <param name="description"></param>
		/// <param name="linkLabel">Label used in the Jira description backlink, e.g. "Test Issue 1234"</param>
		/// <param name="link">URL the backlink should point to</param>
		/// <param name="cancellationToken"></param>
		Task<(string? key, string? url)> CreateIssueAsync(IUser user, string? externalIssueUser, string summary, string projectId, string componentId, string issueType, string? description, string? linkLabel, string? link, CancellationToken cancellationToken);

		/// <summary>
		///  Get projects for provided keys
		/// </summary>
		/// <param name="streamConfig"></param>
		/// <param name="cancellationToken"></param>
		/// <returns></returns>;
		Task<List<IExternalIssueProject>> GetProjectsAsync(StreamConfig streamConfig, CancellationToken cancellationToken);
	}

	/// <summary>
	/// Thrown when an external issue tracker rejects or fails a request
	/// </summary>
	public class ExternalIssueServiceException : Exception
	{
		/// <summary>
		/// Status code returned by the external tracker, or null if there was no response (timeout, connection failure)
		/// </summary>
		public HttpStatusCode? StatusCode { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="statusCode">Status code returned by the external tracker, or null if there was no response</param>
		/// <param name="message">Human-readable description of the failure</param>
		/// <param name="innerException">The underlying exception, if any</param>
		public ExternalIssueServiceException(HttpStatusCode? statusCode, string message, Exception? innerException = null)
			: base(message, innerException)
		{
			StatusCode = statusCode;
		}
	}

	/// <summary>
	/// Default external issue service
	/// </summary>
	public class DefaultExternalIssueService : IExternalIssueService
	{
		/// <inheritdoc/>
		public string? GetIssueUrl(string key)
		{
			return null;
		}

		/// <inheritdoc/>
		public Task<List<IExternalIssue>> GetIssuesAsync(string[] keys, CancellationToken cancellationToken)
		{
			return Task.FromResult(new List<IExternalIssue>());
		}

		/// <inheritdoc/>
		public Task<(string? key, string? url)> CreateIssueAsync(IUser user, string? externalIssueUser, int issueId, string summary, string projectId, string componentId, string issueType, string? description, string? hordeIssueLink, CancellationToken cancellationToken)
		{
			throw new NotImplementedException();
		}

		/// <inheritdoc/>
		public Task<(string? key, string? url)> CreateIssueAsync(IUser user, string? externalIssueUser, string summary, string projectId, string componentId, string issueType, string? description, string? linkLabel, string? link, CancellationToken cancellationToken)
		{
			throw new NotImplementedException();
		}

		/// <inheritdoc/>
		public Task<List<IExternalIssueProject>> GetProjectsAsync(StreamConfig streamConfig, CancellationToken cancellationToken)
		{
			return Task.FromResult(new List<IExternalIssueProject>());
		}

		/// <inheritdoc/>
		public Task StartAsync(CancellationToken token) => Task.CompletedTask;

		/// <inheritdoc/>
		public Task StopAsync(CancellationToken token) => Task.CompletedTask;
	}
}