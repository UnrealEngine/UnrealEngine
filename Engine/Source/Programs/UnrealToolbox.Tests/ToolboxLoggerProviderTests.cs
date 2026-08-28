// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolboxLoggerProviderTests
	{
		[Fact]
		public void EpicTextSinkRetainsFailureReasonInnerExceptionAndStack()
		{
			using StringWriter output = new StringWriter();
			using TextWriterTraceListener listener = new TextWriterTraceListener(output);
			using DefaultLoggerProvider epicProvider = new DefaultLoggerProvider();
			ILogger inner = epicProvider.CreateLogger("Deployment");
			using IDisposable loggerLifetime = Assert.IsAssignableFrom<IDisposable>(inner);
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(new TestProvider(inner));
			Exception exception = CreateDeploymentException();
			Trace.Listeners.Add(listener);
			try
			{
				provider.CreateLogger("Deployment").LogWarning(exception, "Error updating marketplace deployment.");
				string text = output.ToString();
				Assert.Contains("Error updating marketplace deployment.", text, StringComparison.Ordinal);
				Assert.Contains("Unable to promote staging directory.", text, StringComparison.Ordinal);
				Assert.Contains("System.UnauthorizedAccessException", text, StringComparison.Ordinal);
				Assert.Contains("Simulated staging access denied.", text, StringComparison.Ordinal);
				Assert.Contains(nameof(CreateDeploymentException), text, StringComparison.Ordinal);
			}
			finally
			{
				Trace.Listeners.Remove(listener);
			}
		}

		[Fact]
		public void DiagnosticFormattingPreservesStructuredStateAndScope()
		{
			CapturingLogger inner = new CapturingLogger();
			TestProvider innerProvider = new TestProvider(inner);
			using (ToolboxLoggerProvider provider = new ToolboxLoggerProvider(innerProvider))
			{
				ILogger logger = provider.CreateLogger("UGS");
				object scopeState = new object();
				using IDisposable? scope = logger.BeginScope(scopeState);
				KeyValuePair<string, object?>[] state = { new KeyValuePair<string, object?>("ToolId", "launch-it") };
				Exception exception = CreateDeploymentException();
				EventId eventId = new EventId(42);
				logger.Log(LogLevel.Error, eventId, state, exception, (_, _) => "Deployment failed");

				Assert.Equal("UGS", innerProvider.Category);
				Assert.Same(scopeState, inner.ScopeState);
				Assert.Same(inner, scope);
				Assert.Same(state, inner.State);
				Assert.Same(exception, inner.Exception);
				Assert.Equal(eventId, inner.EventId);
				Assert.Equal(LogLevel.Error, inner.Level);
				Assert.StartsWith("Deployment failed" + Environment.NewLine, inner.Text, StringComparison.Ordinal);
			}
			Assert.True(innerProvider.Disposed);
		}

		[Fact]
		public void PlainMessagesStayUnchangedAndDisabledMessagesAreNotFormatted()
		{
			CapturingLogger inner = new CapturingLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(new TestProvider(inner));
			ILogger logger = provider.CreateLogger("Test");
			logger.LogInformation("Updated {ToolId}", "launch-it");
			Assert.Equal("Updated launch-it", inner.Text);
			Assert.Null(inner.Exception);
			Assert.Equal(1, inner.Count);

			inner.Enabled = false;
			Assert.False(logger.IsEnabled(LogLevel.Error));
			logger.Log(LogLevel.Error, new EventId(), "ignored", CreateDeploymentException(),
				(_, _) => throw new InvalidOperationException("Disabled logs must not be formatted."));
			Assert.Equal(1, inner.Count);
		}

		[Fact]
		public void AggregateFailuresKeepEveryCause()
		{
			CapturingLogger inner = new CapturingLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(new TestProvider(inner));
			AggregateException exception = new AggregateException(new IOException("First failure"), new TimeoutException("Second failure"));
			provider.CreateLogger("Test").LogWarning(exception, "Background work failed");
			Assert.Contains("System.IO.IOException: First failure", inner.Text, StringComparison.Ordinal);
			Assert.Contains("System.TimeoutException: Second failure", inner.Text, StringComparison.Ordinal);
		}

		static Exception CreateDeploymentException()
		{
			try
			{
				throw new UnauthorizedAccessException("Simulated staging access denied.");
			}
			catch (UnauthorizedAccessException exception)
			{
				return new IOException("Unable to promote staging directory.", exception);
			}
		}

		sealed class TestProvider : ILoggerProvider
		{
			readonly ILogger _logger;
			public string? Category { get; private set; }
			public bool Disposed { get; private set; }

			public TestProvider(ILogger logger) => _logger = logger;
			public ILogger CreateLogger(string categoryName)
			{
				Category = categoryName;
				return _logger;
			}
			public void Dispose() => Disposed = true;
		}

		sealed class CapturingLogger : ILogger, IDisposable
		{
			public bool Enabled { get; set; } = true;
			public object? State { get; private set; }
			public object? ScopeState { get; private set; }
			public Exception? Exception { get; private set; }
			public EventId EventId { get; private set; }
			public LogLevel Level { get; private set; }
			public string Text { get; private set; } = String.Empty;
			public int Count { get; private set; }

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull
			{
				ScopeState = state;
				return this;
			}

			public bool IsEnabled(LogLevel logLevel) => Enabled;
			public void Dispose() { }

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				Count++;
				State = state;
				Exception = exception;
				EventId = eventId;
				Level = logLevel;
				Text = formatter(state, exception);
			}
		}
	}
}
