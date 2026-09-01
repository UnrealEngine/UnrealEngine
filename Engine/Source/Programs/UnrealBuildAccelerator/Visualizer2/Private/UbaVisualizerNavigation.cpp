// Copyright Epic Games, Inc. All Rights Reserved.
#include "UbaVisualizer.h"
#include <cmath>

namespace uba
{
	void Visualizer::PanView(float dx, float dy)
	{
		if (m_selectionPinned) return;
		float x = m_scrollPosX, y = m_scrollPosY;
		m_scrollPosX = Max(Min(0.0f, float(m_clientWidth - m_contentWidth)), Min(0.0f, x + dx));
		m_scrollPosY = Max(Min(0.0f, float(m_clientHeight - m_contentHeight)), Min(0.0f, y + dy));
		if (dx != 0.0f) m_autoScroll = !m_traceView.finished && m_scrollPosX <= float(m_clientWidth - m_contentWidth);
		if (x != m_scrollPosX || y != m_scrollPosY) { UpdateScrollbars(true); UpdateSelection(); Redraw(false); }
	}

	bool Visualizer::HandleScroll(POINT point, float dx, float dy, bool control, bool horizontalZoom)
	{
		// Pinned cards own every wheel gesture, including modifier keys. Fractional
		// trackpad deltas must accumulate instead of being rounded away per event.
		if (m_selectionPinned)
		{
			m_tooltipScrollRemainder -= dy / 3.0f;
			int pixels = int(m_tooltipScrollRemainder);
			m_tooltipScrollRemainder -= float(pixels);
			if (pixels) { m_tooltipScroll = Max(0, m_tooltipScroll + pixels); Redraw(false); }
			return false;
		}
		Visualizer::UpdateSelection(point);
		if (!control && !horizontalZoom && !m_config.ScaleHorizontalWithScrollWheel)
		{
			m_zoomScrollTarget = ~0u; m_zoomScrollRemainder = 0;
			PanView(dx, dy); return false;
		}
		if (control)
		{
			u32 target = !IsActiveWorkView() && (m_statsSelected || m_activeProcessGraphSelected || m_activeSection == 4) ? 4 : m_activeSection;
			if (target != m_zoomScrollTarget) { m_zoomScrollTarget = target; m_zoomScrollRemainder = 0; }
			m_zoomScrollRemainder += dy;
			int steps = int(m_zoomScrollRemainder / 120.0f);
			if (!steps) return false;
			m_zoomScrollRemainder -= float(steps) * 120.0f;
			if (target == 4) { SetGraphHeight(GetGraphHeight() + steps * 8); return true; }
			if (target == 0 || target == 3)
			{
				m_config.fontSize = u32(Max(8, Min(30, int(m_config.fontSize) + steps)));
				UpdateDefaultFont();
			}
			else if (target == 1)
				m_config.maxActiveProcessHeight = u32(Max(5, Min(32, int(m_config.maxActiveProcessHeight) + steps)));
			else if (target == 2)
			{
				float oldZoom = m_zoomValue;
				m_config.boxHeight = u32(Max(1, Min(128, int(m_config.boxHeight) + steps)));
				UpdateProcessFont();
				// Lane height is independent of the time axis.
				m_config.horizontalScaleValue *= oldZoom / m_zoomValue;
				DirtyBitmaps(true);
			}
			else return false;
			RecalculateLayout(); UpdateSelection(); Redraw(false); return true;
		}
		m_zoomScrollTarget = ~0u; m_zoomScrollRemainder = 0;
		float delta = dy != 0 ? dy : dx;
		if (delta == 0.0f) return false;
		float oldScale = m_config.horizontalScaleValue;
		if (IsActiveWorkView()) oldScale = float(GetPanelTimeTransform(GetPlayTime()).pixelsPerSecond / (50.0 * m_zoomValue));
		float scale = Max(0.001f, Min(1000.0f, oldScale * float(std::exp(Max(-4.0f, Min(4.0f, delta * 0.0006f))))));
		float anchor = float(point.x - m_progressRectLeft);
		m_scrollPosX = Min(0.0f, (m_scrollPosX - anchor) * (scale / Max(oldScale, 0.001f)) + anchor);
		m_config.horizontalScaleValue = scale;
		m_config.AutoScaleHorizontal = false; m_autoScroll = false;
		if (scale > oldScale) DirtyBitmaps(true);
		else if (m_config.ShowReadWriteColors)
			for (auto& session : m_traceView.sessions)
				for (auto& processor : session.processors)
					for (auto& process : processor.processes)
						if (process.createFilesTime || process.writeFilesTime) process.bitmapDirty = true;
		RecalculateLayout(); PanView(0, 0); UpdateSelection(); Redraw(false);
		return true;
	}
}
