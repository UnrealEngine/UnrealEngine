// Copyright Epic Games, Inc. All Rights Reserved.

using CSVStats;
using PerfReportTool;
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Numerics;
using System.Runtime.Versioning;
using System.Text.Json;
using System.Xml.Linq;

namespace PerfSummaries
{
	class MapOverlaySummary : Summary
	{
		class MapOverlayEvent
		{
			public MapOverlayEvent(string inName)
			{
				name = inName;
			}
			public MapOverlayEvent(XElement element)
			{
			}
			public string name;
			public string summaryStatName;
			public string shortName;
			public string lineColor;
		};

		struct SVGPosition
		{
			public int X;
			public int Y;
		};

		class MapOverlay
		{
			public MapOverlay(XElement element, XmlVariableMappings vars)
			{
				positionStatNames[0] = element.GetSafeAttribute<string>(vars, "xStat");
				positionStatNames[1] = element.GetSafeAttribute<string>(vars, "yStat");
				positionStatNames[2] = element.GetSafeAttribute<string>(vars, "zStat");
				summaryStatNamePrefix = element.GetSafeAttribute<string>(vars, "summaryStatNamePrefix"); // unused!
				lineColor = element.GetSafeAttribute<string>(vars, "lineColor", "#ffffff");
				foreach (XElement eventEl in element.Elements("event"))
				{
					MapOverlayEvent ev = new MapOverlayEvent(eventEl.GetRequiredAttribute<string>(vars, "name"));
					ev.shortName = eventEl.GetSafeAttribute<string>(vars, "shortName");
					ev.summaryStatName = eventEl.GetSafeAttribute<string>(vars, "summaryStatName"); // unused!
					ev.lineColor = eventEl.GetSafeAttribute<string>(vars, "lineColor");
					if (eventEl.GetSafeAttribute<bool>(vars, "isStartEvent", false))
					{
						startEvents.Add(ev);
					}
					events.Add(ev);
				}
			}
			public string[] positionStatNames = new string[3];
			public string summaryStatNamePrefix;
			public List<MapOverlayEvent> startEvents = new List<MapOverlayEvent>();
			public string lineColor;
			public List<MapOverlayEvent> events = new List<MapOverlayEvent>();
		}

		public MapOverlaySummary(XElement element, XmlVariableMappings vars, string baseXmlDirectory)
		{
			ReadStatsFromXML(element, vars);
			if (stats.Count != 0)
			{
				throw new Exception("<stats> element is not supported");
			}

			sourceImagePath = element.GetSafeAttribute<string>(vars, "sourceImage");
			if (baseXmlDirectory == null)
			{
				throw new Exception("BaseXmlDirectory not specified");
			}
			if (!System.IO.Path.IsPathRooted(sourceImagePath))
			{
				sourceImagePath = System.IO.Path.GetFullPath(System.IO.Path.Combine(baseXmlDirectory, sourceImagePath));
			}

			string transformtext = element.GetSafeAttribute(vars, "transform", "");
			if (transformtext.Length == 0)
			{
				// support for previous metadata
				float offsetX = element.GetSafeAttribute<float>(vars, "offsetX", 0.0f);
				float offsetY = element.GetSafeAttribute<float>(vars, "offsetY", 0.0f);
				float scale = element.GetSafeAttribute<float>(vars, "scale", 1.0f);

				transform[0] = scale * 0.5f;
				transform[1] = 0.0f;
				transform[2] = 0.0f;
				transform[3] = -scale * 0.5f;
				transform[4] = offsetX * 0.5f + 0.5f;
				transform[5] = -offsetY * 0.5f + 0.5f;
			}
			else
			{
				transform = Array.ConvertAll(transformtext.Split(' ', StringSplitOptions.RemoveEmptyEntries), float.Parse);
			}

			string fulltransformtext = element.GetSafeAttribute(vars, "transformFull", "");
			if (fulltransformtext.Length != 0)
			{
				fullTransform = Array.ConvertAll(fulltransformtext.Split(' ', StringSplitOptions.RemoveEmptyEntries), float.Parse);
				if (fullTransform.Length != 16)
				{
					throw new Exception("Malformed transform detected");
				}

				transformMatrix = new Matrix4x4(fullTransform[0], fullTransform[1], fullTransform[2], fullTransform[3],
												fullTransform[4], fullTransform[5], fullTransform[6], fullTransform[7],
												fullTransform[8], fullTransform[9], fullTransform[10], fullTransform[11],
												fullTransform[12], fullTransform[13], fullTransform[14], fullTransform[15]);
			}

			title = element.GetSafeAttribute(vars, "title", "Events");
			destImageFilename = element.GetRequiredAttribute<string>(vars, "destImage");
			imageWidth = element.GetSafeAttribute<float>(vars, "width", 250.0f);
			imageHeight = element.GetSafeAttribute<float>(vars, "height", 250.0f);
			framesPerLineSegment = element.GetSafeAttribute<int>(vars, "framesPerLineSegment", 5);
			lineSplitDistanceThreshold = element.GetSafeAttribute<float>(vars, "lineSplitDistanceThreshold", float.MaxValue);
			createCroppedImage = element.GetSafeAttribute<bool>(vars, "createCroppedImage", false);
			bScrubber = element.GetSafeAttribute<bool>(vars, "scrubber", false);

			foreach (XElement overlayEl in element.Elements("overlay"))
			{
				MapOverlay overlay = new MapOverlay(overlayEl, vars);
				overlays.Add(overlay);
				stats.Add(overlay.positionStatNames[0]);
				stats.Add(overlay.positionStatNames[1]);
				stats.Add(overlay.positionStatNames[2]);
			}
		}
		public MapOverlaySummary() { }

		public override string GetName() { return "mapoverlay"; }

		int toSvgX(float worldX, float worldY)
		{
			float svgX = worldX * transform[0] + worldY * transform[1] + transform[4];
			svgX *= imageWidth;
			return (int)(svgX + 0.5f);
		}

		int toSvgY(float worldX, float worldY)
		{
			float svgY = worldX * transform[2] + worldY * transform[3] + transform[5];
			svgY *= imageHeight;
			return (int)(svgY + 0.5f);
		}

		SVGPosition toSVGLocation(float worldX, float worldY, Rectangle imageRegion)
		{
			Vector3 svgPos;

			// TODO: Remove when we fully support full transforms
			if (fullTransform != null)
			{
				// These seem backwards?
				Vector3 worldPos3D = new Vector3(worldY, worldX, 0.0f);
				svgPos = Vector3.Transform(worldPos3D, transformMatrix);

				svgPos.Y = -svgPos.Y;
				// From -1<>1 to 0<>1
				svgPos.X += 1.0f;
				svgPos.Y += 1.0f;
				svgPos.X *= 0.5f;
				svgPos.Y *= 0.5f;

				// To Image Size
				svgPos.X *= imageWidth;
				svgPos.Y *= imageHeight;
			}
			else
			{
				svgPos.X = toSvgX(worldX, worldY);
				svgPos.Y = toSvgY(worldX, worldY);
			}

			// Scale to SubImage
			if (imageRegion.Width != imageWidth || imageRegion.Height != imageHeight)
			{
				svgPos.X = (svgPos.X - imageRegion.X) / imageRegion.Width * imageWidth;
				svgPos.Y = (svgPos.Y - imageRegion.Y) / imageRegion.Height * imageHeight;
			}

			return new SVGPosition()
			{
				X = (int)(svgPos.X + 0.5f),
				Y =	(int)(svgPos.Y + 0.5f),
			};
		}

		SVGPosition toSVGLocationClamped(float worldX, float worldY, Rectangle imageRegion, int imagePadding)
		{
			SVGPosition svgPos = toSVGLocation(worldX, worldY, imageRegion);
			svgPos.X += imagePadding;
			svgPos.Y += imagePadding;
			svgPos.X = Math.Min(Math.Max(0, svgPos.X), (int)imageWidth);
			svgPos.Y = Math.Min(Math.Max(0, svgPos.Y), (int)imageHeight);
			return svgPos;
		}

		private void CopyAndResizeImage(string sourceImagePath, string destImagePath, int destWidth, int destHeight)
		{
			if (!OperatingSystem.IsWindowsVersionAtLeast(6, 1))
			{
				Console.WriteLine("CopyAndResizeImage is not supported on this platform!");
				return;
			}
			Console.WriteLine("Downsampling map image.\n  Source: " + sourceImagePath + "\n  Dest  : " + destImagePath);
			using (FileStream fileStream = new FileStream(sourceImagePath, FileMode.Open, FileAccess.Read))
			{
				Console.WriteLine("Reading source image");
				using (var image = System.Drawing.Image.FromStream(fileStream))
				{
					Console.WriteLine("Generating downsampled image");
					var thumbnail = image.GetThumbnailImage(destWidth, destHeight, null, IntPtr.Zero);
					using (var destImageStream = new FileStream(destImagePath, FileMode.OpenOrCreate, FileAccess.Write))
					{
						Console.WriteLine("Saving downsampled map image: " + destImagePath);
						thumbnail.Save(destImageStream, ImageFormat.Jpeg);
					}
				}
			}
		}

		private void CopyAndTrimImage(string sourceImagePath, string destImagePath, int destWidth, int destHeight, Rectangle subRegion)
		{
			if (!OperatingSystem.IsWindowsVersionAtLeast(6, 1))
			{
				Console.WriteLine("CopyAndTrimImage is not supported on this platform!");
				return;
			}

			Console.WriteLine("Generating sub map image.\n  Source: " + sourceImagePath + "\n  Dest  : " + destImagePath);

			using (FileStream fileStream = new FileStream(sourceImagePath, FileMode.Open, FileAccess.Read))
			{
				Console.WriteLine("Reading source image");
				using (var image = Image.FromStream(fileStream))
				{
					Rectangle scaledSubRegion = subRegion;
					float subRegionScaleW = image.Width / imageWidth;
					float subRegionScaleH = image.Height / imageHeight;
					scaledSubRegion.X = (int)((float)scaledSubRegion.X * subRegionScaleW);
					scaledSubRegion.Width = (int)((float)scaledSubRegion.Width * subRegionScaleW);
					scaledSubRegion.Y = (int)((float)scaledSubRegion.Y * subRegionScaleH);
					scaledSubRegion.Height = (int)((float)scaledSubRegion.Height * subRegionScaleH);

					if (scaledSubRegion.Width > 0 && scaledSubRegion.Height > 0)
					{
						// Trimming
						Console.WriteLine("Generating Cropped Image");
						using (Bitmap croppedBitmap = new Bitmap(scaledSubRegion.Width, scaledSubRegion.Height))
						{
							using (Graphics graphics = Graphics.FromImage(croppedBitmap))
							{
								graphics.DrawImage(image, new Rectangle(0, 0, scaledSubRegion.Width, scaledSubRegion.Height),
												   scaledSubRegion, GraphicsUnit.Pixel);

								using (var thumbnail = croppedBitmap.GetThumbnailImage(destWidth, destHeight, null, IntPtr.Zero))
								{
									using (var destImageStream = new FileStream(destImagePath, FileMode.OpenOrCreate, FileAccess.Write))
									{
										Console.WriteLine("Saving trimmed map image: " + destImagePath);
										thumbnail.Save(destImageStream, ImageFormat.Jpeg);
									}
								}
							}
						}
					}
					else 
					{
						Console.WriteLine("Failed to scale image correctly!");
					}
				}
			}
		}

		public override HtmlSection WriteSummaryData(bool bWriteHtml, CsvStats csvStats, CsvStats csvStatsUnstripped, bool bWriteSummaryCsv, SummaryTableRowData rowData, string htmlFileName)
		{
			HtmlSection htmlSection = null;

			// Output HTML
			if (bWriteHtml)
			{
				string outputDirectory = System.IO.Path.GetDirectoryName(System.IO.Path.GetFullPath(htmlFileName));
				string outputMapFilename = System.IO.Path.Combine(outputDirectory, destImageFilename);
				bool bSourceImageExists = File.Exists(sourceImagePath);

				// Skip the copy if the output file already exists
				if (!File.Exists(outputMapFilename))
				{
					if (!bSourceImageExists)
					{
						// Omit the section rather than display a broken image
						Console.WriteLine("[Warning] Can't find source map image: " + sourceImagePath);
						return null;
					}
					// Copy the file to the reports folder and reset attributes to ensure it's not readonly if the source is
					//					File.Copy(sourceImagePath, outputMapFilename);
					//					File.SetAttributes(outputMapFilename, FileAttributes.Normal);
					CopyAndResizeImage(sourceImagePath, outputMapFilename, (int)imageWidth, (int)imageHeight);
				}

				string sectionId = MakeSectionId(title);
				htmlSection = new HtmlSection(title, bStartCollapsed, sectionId);
				Rectangle imageRegion = new Rectangle(0, 0, (int)imageWidth, (int)imageHeight);

				// Ids and regions of the generated map images, so the scrubber can drive a marker on each
				List<(string Id, Rectangle Region)> mapSvgs = new List<(string Id, Rectangle Region)>();
				string mapSvgId = bScrubber ? sectionId + "_map0" : null;
				GenerateImageSection(csvStats, htmlSection, imageRegion, destImageFilename, mapSvgId);
				if (bScrubber)
				{
					mapSvgs.Add((mapSvgId, imageRegion));
				}

				if (createCroppedImage)
				{
					// Generate Sub Image Location, Padded to give a small border.
					int extraImagePadding = 3;
					SVGPosition minPos = toSVGLocationClamped(eventDimensions.minX, eventDimensions.minY, imageRegion, -extraImagePadding);
					SVGPosition maxPos = toSVGLocationClamped(eventDimensions.maxX, eventDimensions.maxY, imageRegion, extraImagePadding);

					if (minPos.X != maxPos.X && minPos.Y != maxPos.Y)
					{
						// Center the map.
						int SubRegionWidth = (int)(maxPos.X - minPos.X);
						int SubRegionHeight = (int)(maxPos.Y - minPos.Y);
						int CenterX = minPos.X + (SubRegionWidth / 2);
						int CenterY = minPos.Y + (SubRegionHeight / 2);
						int UniformDim = Math.Max(SubRegionWidth, SubRegionHeight);
						Rectangle subRegion = new Rectangle(CenterX - (UniformDim / 2), CenterY - (UniformDim / 2), UniformDim, UniformDim);
						// Clamps us to the original image bounds in case we overflow it.
						subRegion = Rectangle.Intersect(subRegion, imageRegion);

						string croppedImageName = "crop_" + destImageFilename;
						string outputTrimMapFilename = System.IO.Path.Combine(outputDirectory, croppedImageName);

						// Skip the copy if the output file already exists
						bool bHasCroppedImage = File.Exists(outputTrimMapFilename);
						if (!bHasCroppedImage)
						{
							if (bSourceImageExists)
							{
								CopyAndTrimImage(sourceImagePath, outputTrimMapFilename, (int)imageWidth, (int)imageHeight, subRegion);
								bHasCroppedImage = File.Exists(outputTrimMapFilename);
							}
							else
							{
								Console.WriteLine("[Warning] Can't find source map image: " + sourceImagePath);
							}
						}

						if (bHasCroppedImage)
						{
							string croppedSvgId = bScrubber ? sectionId + "_map1" : null;
							GenerateImageSection(csvStats, htmlSection, subRegion, croppedImageName, croppedSvgId);
							if (bScrubber)
							{
								mapSvgs.Add((croppedSvgId, subRegion));
							}
						}
					}
				}

				if (bScrubber)
				{
					// The scrubber is optional, so a problem with it must never stop the report being written.
					// It uses the unstripped stats so its frame numbers line up with the graphs, which aren't stripped.
					try
					{
						WriteScrubber(csvStatsUnstripped, htmlSection, sectionId + "_scrubber", mapSvgs);
					}
					catch (Exception e)
					{
						Console.WriteLine("[Warning] Map scrubber omitted: " + e.Message);
					}
				}
			}

			// Output row data
			if (rowData != null)
			{
			}
			return htmlSection;
		}

		// If start events are specified, the overlay starts at the first frame one occurs on (which may be frame 0)
		private static int GetOverlayStartFrame(MapOverlay overlay, CsvStats csvStats)
		{
			foreach (CsvEvent ev in csvStats.Events)
			{
				foreach (MapOverlayEvent startEv in overlay.startEvents)
				{
					if (CsvStats.DoesSearchStringMatch(ev.Name, startEv.name))
					{
						return ev.Frame;
					}
				}
			}
			return 0;
		}

		// The overlay's events from its start frame on, in configured event order, as (CSV event, map event) pairs
		private static List<KeyValuePair<CsvEvent, MapOverlayEvent>> GetOverlayEvents(MapOverlay overlay, CsvStats csvStats, int startFrame)
		{
			List<KeyValuePair<CsvEvent, MapOverlayEvent>> overlayEvents = new List<KeyValuePair<CsvEvent, MapOverlayEvent>>();
			foreach (MapOverlayEvent mapEvent in overlay.events)
			{
				foreach (CsvEvent ev in csvStats.GetEventsMatchingString(mapEvent.name))
				{
					if (ev.Frame >= startFrame)
					{
						overlayEvents.Add(new KeyValuePair<CsvEvent, MapOverlayEvent>(ev, mapEvent));
					}
				}
			}
			return overlayEvents;
		}

		private static string GetEventLabel(CsvEvent ev, MapOverlayEvent mapEvent)
		{
			return mapEvent.shortName != null ? mapEvent.shortName : ev.Name;
		}

		// Overlays without both position stats aren't drawn
		private static bool TryGetPositionStats(MapOverlay overlay, CsvStats csvStats, out StatSamples xStat, out StatSamples yStat)
		{
			xStat = csvStats.GetStat(overlay.positionStatNames[0]);
			yStat = csvStats.GetStat(overlay.positionStatNames[1]);
			return xStat != null && yStat != null;
		}

		private void GenerateImageSection(CsvStats csvStats, HtmlSection htmlSection, Rectangle imageRegion, string imageName, string svgId)
		{
			// Check if the file exists in the output directory
			string idAttribute = svgId != null ? " id='" + svgId + "'" : "";
			htmlSection.WriteLine("<svg" + idAttribute + " version='1.1' xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' width='" + imageWidth + "' height='" + imageHeight + "'>");
			htmlSection.WriteLine("<image href='" + imageName + "' width='" + imageWidth + "' height='" + imageHeight + "' />");

			// Draw the overlays
			foreach (MapOverlay overlay in overlays)
			{
				if (!TryGetPositionStats(overlay, csvStats, out StatSamples xStat, out StatSamples yStat))
				{
					continue;
				}

				int startFrame = GetOverlayStartFrame(overlay, csvStats);
				List<KeyValuePair<CsvEvent, MapOverlayEvent>> overlayEvents = GetOverlayEvents(overlay, csvStats, startFrame);

				// Make a mapping from frame to map indices
				List<KeyValuePair<int, MapOverlayEvent>> frameEvents = overlayEvents.Select(pair => new KeyValuePair<int, MapOverlayEvent>(pair.Key.Frame, pair.Value)).ToList();
				frameEvents.Sort((pair0, pair1) => pair0.Key.CompareTo(pair1.Key));
				int eventIndex = 0;

				// Draw the lines
				string currentLineColor = overlay.lineColor;
				string lineStartTemplate = "<polyline style='fill:none;stroke-width:1.3;stroke:{LINECOLOUR}' points='";
				htmlSection.Write(lineStartTemplate.Replace("{LINECOLOUR}", currentLineColor));
				float adjustedLineSplitDistanceThreshold = lineSplitDistanceThreshold * framesPerLineSegment;
				float oldx = 0;
				float oldy = 0;
				int lastFrameIndex = -1;
				for (int i = startFrame; i < xStat.samples.Count; i += framesPerLineSegment)
				{
					float x = xStat.samples[i];
					float y = yStat.samples[i];
					SVGPosition svgPos = toSVGLocation(x, y, imageRegion);

					string lineCoordsStr = svgPos.X + "," + svgPos.Y + " ";

					eventDimensions.minX = Math.Min(eventDimensions.minX, x);
					eventDimensions.maxX = Math.Max(eventDimensions.maxX, x);
					eventDimensions.minY = Math.Min(eventDimensions.minY, y);
					eventDimensions.maxY = Math.Max(eventDimensions.maxY, y);

					// Figure out which event we're up to so we can do color changes
					bool restartLineStrip = false;
					while (eventIndex < frameEvents.Count && lastFrameIndex < frameEvents[eventIndex].Key && i >= frameEvents[eventIndex].Key)
					{
						MapOverlayEvent mapEvent = frameEvents[eventIndex].Value;
						string newLineColor = mapEvent.lineColor != null ? mapEvent.lineColor : overlay.lineColor;
						// If we changed color, restart the line strip
						if (newLineColor != currentLineColor)
						{
							currentLineColor = newLineColor;
							restartLineStrip = true;
						}
						eventIndex++;
					}

					// If the distance between this point and the last is over the threshold, restart the line strip
					float maxManhattanDist = Math.Max(Math.Abs(x - oldx), Math.Abs(y - oldy));
					if (maxManhattanDist > adjustedLineSplitDistanceThreshold)
					{
						restartLineStrip = true;
					}
					else
					{
						htmlSection.Write(lineCoordsStr);
					}

					if (restartLineStrip)
					{
						htmlSection.WriteLine("'/>");
						htmlSection.Write(lineStartTemplate.Replace("{LINECOLOUR}", currentLineColor));
						htmlSection.Write(lineCoordsStr);
					}
					oldx = x;
					oldy = y;
					lastFrameIndex = i;
				}
				htmlSection.WriteLine("'/>");

				// Plot the events 
				float circleRadius = 3;
				string eventColourString = "#ffffff";
				foreach (KeyValuePair<CsvEvent, MapOverlayEvent> pair in overlayEvents)
				{
					CsvEvent ev = pair.Key;
					string eventText = GetEventLabel(ev, pair.Value);
					float x = xStat.samples[ev.Frame];
					float y = yStat.samples[ev.Frame];
					SVGPosition svgPos = toSVGLocation(x, y, imageRegion);
					htmlSection.Write("<circle cx='" + svgPos.X + "' cy='" + svgPos.Y + "' r='" + circleRadius + "' fill='" + eventColourString + "' fill-opacity='1.0'/>");
					htmlSection.WriteLine("<text x='" + (svgPos.X + 5) + "' y='" + svgPos.Y + "' text-anchor='left' style='font-family: Verdana;fill: #ffffff; font-size: " + 9 + "px;'>" + eventText + "</text>");
				}
			}

			// Scrubber position markers, drawn last so they sit on top of every overlay. Positioned by the scrubber script.
			if (svgId != null)
			{
				for (int overlayIndex = 0; overlayIndex < overlays.Count; overlayIndex++)
				{
					MapOverlay overlay = overlays[overlayIndex];
					if (!TryGetPositionStats(overlay, csvStats, out _, out _))
					{
						continue;
					}
					htmlSection.WriteLine("<g id='" + svgId + "_marker" + overlayIndex + "' visibility='hidden' pointer-events='none'>" +
						"<circle r='8' fill='none' stroke='" + overlay.lineColor + "' stroke-width='2.5'/>" +
						"<circle r='4' fill='#ffffff' stroke='#000000' stroke-width='1.5'/></g>");
				}
			}

			//htmlSection.WriteLine("<text x='50%' y='" + (imageHeight * 0.05) + "' text-anchor='middle' style='font-family: Verdana;fill: #FFFFFF; stroke: #C0C0C0;  font-size: " + 20 + "px;'>" + title + "</text>");
			htmlSection.WriteLine("</svg>");
		}

		// Per-frame values change little between frames, so the scrubber data stores each value as the difference from
		// the previous one, which keeps the numbers short. The scrubber script decodes them with a running sum.
		private static long[] DeltaEncode(long[] values)
		{
			long[] deltas = new long[values.Length];
			long previous = 0;
			for (int i = 0; i < values.Length; i++)
			{
				deltas[i] = values[i] - previous;
				previous = values[i];
			}
			return deltas;
		}

		// Positions far outside any map are treated as bad samples
		const float MaxPositionMagnitude = 1.0e9f;

		// The samples, with non-finite or out of range ones replaced by the previous good value. JSON can't carry
		// non-finite values, and huge ones would overflow the delta encoding and shift every later position.
		private static float[] CleanSamples(StatSamples stat)
		{
			float[] values = new float[stat.samples.Count];
			float previous = 0.0f;
			for (int i = 0; i < values.Length; i++)
			{
				float value = stat.samples[i];
				if (float.IsFinite(value) && Math.Abs(value) <= MaxPositionMagnitude)
				{
					previous = value;
				}
				values[i] = previous;
			}
			return values;
		}

		private static long[] RoundSamples(float[] values)
		{
			return values.Select(value => (long)Math.Round(value)).ToArray();
		}

		// Writes a timeline scrubber that moves a marker along the player path on each map image, and with Sync graphs on
		// drives every interactive graph in the report to the same CSV frame (CsvToSvg's frame sync)
		private void WriteScrubber(CsvStats csvStats, HtmlSection htmlSection, string scrubberId, List<(string Id, Rectangle Region)> mapSvgs)
		{
			int frameCount = 0;
			List<object> overlayData = new List<object>();
			List<(float[] X, float[] Y)> overlayPositions = new List<(float[] X, float[] Y)>();
			List<KeyValuePair<int, string>> frameEvents = new List<KeyValuePair<int, string>>();
			for (int overlayIndex = 0; overlayIndex < overlays.Count; overlayIndex++)
			{
				MapOverlay overlay = overlays[overlayIndex];
				if (!TryGetPositionStats(overlay, csvStats, out StatSamples xStat, out StatSamples yStat))
				{
					continue;
				}
				StatSamples zStat = overlay.positionStatNames[2] != null ? csvStats.GetStat(overlay.positionStatNames[2]) : null;

				int startFrame = GetOverlayStartFrame(overlay, csvStats);
				frameCount = Math.Max(frameCount, Math.Min(xStat.samples.Count, yStat.samples.Count));
				float[] x = CleanSamples(xStat), y = CleanSamples(yStat);
				overlayPositions.Add((x, y));
				// World positions, for the readout
				overlayData.Add(new
				{
					index = overlayIndex,
					startFrame = startFrame,
					statNames = overlay.positionStatNames.Take(zStat != null ? 3 : 2),
					x = DeltaEncode(RoundSamples(x)),
					y = DeltaEncode(RoundSamples(y)),
					z = zStat != null ? DeltaEncode(RoundSamples(CleanSamples(zStat))) : null
				});

				// The same events that are plotted on the map
				foreach (KeyValuePair<CsvEvent, MapOverlayEvent> pair in GetOverlayEvents(overlay, csvStats, startFrame))
				{
					frameEvents.Add(new KeyValuePair<int, string>(pair.Key.Frame, GetEventLabel(pair.Key, pair.Value)));
				}
			}

			if (overlayData.Count == 0 || frameCount == 0)
			{
				return;
			}

			// Elapsed time per frame, for real-time playback. A bad frame time (non-finite, zero or negative) counts as the
			// previous good one, so the clock never stalls; with no good frame times at all, playback uses a fixed rate.
			long[] timeMs = null;
			StatSamples frameTimeStat = csvStats.GetStat("frametime");
			Predicate<float> isGoodFrameTime = frameTime => float.IsFinite(frameTime) && frameTime > 0.0f;
			int firstGoodFrame = frameTimeStat != null && frameTimeStat.samples.Count >= frameCount ? frameTimeStat.samples.FindIndex(0, frameCount, isGoodFrameTime) : -1;
			if (firstGoodFrame >= 0)
			{
				timeMs = new long[frameCount];
				double elapsedMs = 0.0;
				float frameTime = frameTimeStat.samples[firstGoodFrame];
				for (int i = 0; i < frameCount; i++)
				{
					timeMs[i] = (long)Math.Round(elapsedMs);
					if (isGoodFrameTime(frameTimeStat.samples[i]))
					{
						frameTime = frameTimeStat.samples[i];
					}
					elapsedMs += frameTime;
				}
			}

			// Each overlay's position per frame on each map image, from the toSVGLocation that draws the path, so the marker
			// sits on it. Consecutive frames are mostly the same pixel, so the deltas are small.
			var svgData = mapSvgs.Select(svg => new
			{
				id = svg.Id,
				positions = overlayPositions.Select(overlay =>
				{
					long[] svgX = new long[overlay.X.Length], svgY = new long[overlay.X.Length];
					for (int i = 0; i < overlay.X.Length; i++)
					{
						SVGPosition position = toSVGLocation(overlay.X[i], overlay.Y[i], svg.Region);
						svgX[i] = position.X;
						svgY[i] = position.Y;
					}
					return new { x = DeltaEncode(svgX), y = DeltaEncode(svgY) };
				}).ToList()
			}).ToList();

			var scrubberData = new
			{
				id = scrubberId,
				frameCount = frameCount,
				// Original CSV frame of sample 0, if the stats were cropped (-minx/-beginEvent); graphs use original frames
				frameOffset = csvStats.CroppedFrameOffset,
				timeMs = timeMs != null ? DeltaEncode(timeMs) : null,
				clickRadius = imageWidth * 0.05f,
				svgs = svgData,
				overlays = overlayData,
				events = frameEvents.Distinct().OrderBy(ev => ev.Key).Select(ev => new { frame = ev.Key, name = ev.Value })
			};

			// The default encoder escapes '<', '>' and '&', so event names can't close the script element
			string scrubberJson = JsonSerializer.Serialize(scrubberData);

			htmlSection.WriteLine("<style type='text/css'>");
			// Translucent greys and an inherited text colour, so the panel reads on both the plain report and PRS's dark theme
			htmlSection.WriteLine("  .mapScrubber { box-sizing: border-box; margin: 6px 0px 12px 0px; padding: 8px 10px; color: inherit; background-color: rgba(128, 128, 128, 0.1); border: 1px solid rgba(128, 128, 128, 0.45); font-family: 'Verdana', Times, serif; font-size: 12px }");
			htmlSection.WriteLine("  .mapScrubberRow { display: flex; flex-wrap: wrap; align-items: center; gap: 8px; margin-bottom: 6px }");
			htmlSection.WriteLine("  .mapScrubberRow input[type=range] { flex: 1; min-width: 150px }");
			htmlSection.WriteLine("  .mapScrubberRow input[type=number] { width: 70px }");
			htmlSection.WriteLine("  .mapScrubberReadout { font-variant-numeric: tabular-nums; overflow-wrap: anywhere }");
			htmlSection.WriteLine("  .mapScrubberHelp { color: #808080; font-size: 10px; margin-top: 4px }");
			htmlSection.WriteLine("</style>");

			// Hidden until the script runs, so it doesn't show as dead controls where scripts are disabled (e.g. emails)
			htmlSection.WriteLine("<div id='" + scrubberId + "' class='mapScrubber' style='display:none; width:" + imageWidth + "px'>");
			htmlSection.WriteLine("  <div class='mapScrubberRow'>");
			htmlSection.WriteLine("    <button type='button' data-role='play'>&#9654; Play</button>");
			htmlSection.WriteLine("    <select data-role='speed' title='Playback speed' autocomplete='off'><option value='0.5'>0.5x</option><option value='1' selected>1x</option><option value='2'>2x</option><option value='4'>4x</option><option value='8'>8x</option></select>");
			htmlSection.WriteLine("    <input type='range' data-role='slider' min='0' max='" + (frameCount - 1) + "' value='0' step='1' title='CSV frame' autocomplete='off'>");
			htmlSection.WriteLine("  </div>");
			htmlSection.WriteLine("  <div class='mapScrubberRow'>");
			int firstCsvFrame = csvStats.CroppedFrameOffset;
			htmlSection.WriteLine("    <label>CSV frame <input type='number' data-role='frame' min='" + firstCsvFrame + "' max='" + (firstCsvFrame + frameCount - 1) + "' value='" + firstCsvFrame + "' autocomplete='off'></label>");
			htmlSection.WriteLine("    <select data-role='events' autocomplete='off'><option value=''>Jump to event...</option></select>");
			htmlSection.WriteLine("    <label title='Show every graph in this report at the scrubbed CSV frame, and scrub by dragging in a graph'><input type='checkbox' data-role='sync' autocomplete='off'> Sync graphs</label>");
			htmlSection.WriteLine("  </div>");
			htmlSection.WriteLine("  <div class='mapScrubberReadout' data-role='readout'></div>");
			htmlSection.WriteLine("  <div class='mapScrubberHelp'>Drag the timeline, enter a CSV frame or click near the path to move the marker. " +
				"With Sync graphs on, every graph shows its line and values at the same frame instead of following the mouse; press or drag in a graph to move the marker.</div>");
			htmlSection.WriteLine("</div>");
			htmlSection.WriteLine("<script>");
			htmlSection.WriteLine(ScrubberScript.Value + "(" + scrubberJson + ");");
			htmlSection.WriteLine("</script>");
		}

		// The scrubber's script, embedded from MapOverlayScrubber.js
		static readonly Lazy<string> ScrubberScript = new Lazy<string>(() =>
		{
			using (Stream stream = typeof(MapOverlaySummary).Assembly.GetManifestResourceStream("PerfReportTool.MapOverlayScrubber.js"))
			{
				if (stream == null)
				{
					throw new Exception("MapOverlayScrubber.js is not embedded in the PerfReportTool assembly");
				}
				using (StreamReader reader = new StreamReader(stream))
				{
					return reader.ReadToEnd().TrimEnd();
				}
			}
		});

		public override void PostInit(ReportTypeInfo reportTypeInfo, CsvStats csvStats)
		{
		}

		class MapEventDimensions
		{
			public float minX = float.MaxValue;
			public float maxX = float.MinValue;
			public float minY = float.MaxValue;
			public float maxY = float.MinValue;
		}

		string title;
		string sourceImagePath;
		float[] transform = new float[6];
		float[] fullTransform = null; // Default to null while we transition
		Matrix4x4 transformMatrix = Matrix4x4.Identity;
		string destImageFilename;
		float imageWidth;
		float imageHeight;
		float lineSplitDistanceThreshold;
		int framesPerLineSegment;
		bool createCroppedImage = false;
		bool bScrubber = false;

		List<MapOverlay> overlays = new List<MapOverlay>();
		MapEventDimensions eventDimensions = new MapEventDimensions();
	};

}