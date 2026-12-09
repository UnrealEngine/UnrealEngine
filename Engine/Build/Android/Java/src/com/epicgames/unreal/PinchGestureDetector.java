// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

package com.epicgames.unreal;

import android.content.Context;
import android.view.MotionEvent;
import android.view.ViewConfiguration;

/**
 * Two-finger pinch detector reporting a per-callback span ratio.
 *
 * Android's ScaleGestureDetector imposes a minimum span (config_minScalingSpan, roughly half a
 * centimetre) with no public setter, so fingers closing past it stop producing samples and the
 * pinch appears to stall. It also ends and restarts the gesture whenever the pointer set changes,
 * which forces callers to stitch the pieces back together. This tracks pointer IDs instead, so a
 * finger joining or leaving never re-baselines the span, and matches UIPinchGestureRecognizer's
 * scale semantics: each callback reports the ratio since the previous one, not since the start.
 */
public class PinchGestureDetector
{
	public interface OnPinchGestureListener
	{
		boolean onPinchBegin(PinchGestureDetector detector);
		boolean onPinch(PinchGestureDetector detector);
		void onPinchEnd(PinchGestureDetector detector);
	}

	private static final int INVALID_POINTER_ID = -1;

	// Below a pixel the span is degenerate rather than pinched, and its ratio would swamp a real sample.
	private static final float MIN_SPAN_PIXELS = 1.0f;

	private final OnPinchGestureListener listener;

	// Two fingers resting on the screen jitter; require a real span change before opening the gesture.
	private float spanSlopPixels;

	private int pointerIdA = INVALID_POINTER_ID;
	private int pointerIdB = INVALID_POINTER_ID;

	private float initialSpan = 0.0f;
	private float previousSpan = 0.0f;
	private float currentSpan = 0.0f;
	private boolean bIsInProgress = false;

	public PinchGestureDetector(Context context, OnPinchGestureListener listener)
	{
		this.listener = listener;
		// ScaleGestureDetector's own slop, which is per-device tuning worth keeping.
		spanSlopPixels = ViewConfiguration.get(context).getScaledTouchSlop() * 2.0f;
	}

	/** Span ratio since the previous callback; 1.0 means no change. */
	public float getScaleFactor()
	{
		if (previousSpan < MIN_SPAN_PIXELS || currentSpan < MIN_SPAN_PIXELS)
		{
			return 1.0f;
		}
		return currentSpan / previousSpan;
	}

	public float getCurrentSpan()
	{
		return currentSpan;
	}

	public boolean isInProgress()
	{
		return bIsInProgress;
	}

	public void setSpanSlop(float slopPixels)
	{
		spanSlopPixels = slopPixels;
	}

	public float getSpanSlop()
	{
		return spanSlopPixels;
	}

	public boolean onTouchEvent(MotionEvent event)
	{
		final int action = event.getActionMasked();

		switch (action)
		{
			case MotionEvent.ACTION_DOWN:
			case MotionEvent.ACTION_POINTER_DOWN:
				// A third finger arriving must leave the tracked pair alone, or the span would jump.
				if (!isTracking() && latchPointers(event, INVALID_POINTER_ID))
				{
					initialSpan = previousSpan = currentSpan = computeSpan(event);
				}
				break;

			case MotionEvent.ACTION_MOVE:
				if (!isTracking())
				{
					break;
				}
				currentSpan = computeSpan(event);
				if (bIsInProgress)
				{
					listener.onPinch(this);
					previousSpan = currentSpan;
				}
				else if (Math.abs(currentSpan - initialSpan) >= spanSlopPixels)
				{
					// Discard the slop travel so the gesture opens neutral, as rotation does.
					previousSpan = currentSpan;
					bIsInProgress = listener.onPinchBegin(this);
				}
				break;

			case MotionEvent.ACTION_POINTER_UP:
			{
				final int liftedPointerId = event.getPointerId(event.getActionIndex());
				if (!isTracking() || (liftedPointerId != pointerIdA && liftedPointerId != pointerIdB))
				{
					break;
				}
				// Re-pick from the fingers still down so the pinch rides through, rather than ending
				// and restarting; continuity here is what spares the caller any stitching.
				if (latchPointers(event, liftedPointerId))
				{
					initialSpan = previousSpan = currentSpan = computeSpan(event);
				}
				else
				{
					end();
				}
				break;
			}

			case MotionEvent.ACTION_UP:
			case MotionEvent.ACTION_CANCEL:
				end();
				break;
		}

		return true;
	}

	private boolean isTracking()
	{
		return pointerIdB != INVALID_POINTER_ID;
	}

	private void end()
	{
		if (bIsInProgress)
		{
			bIsInProgress = false;
			listener.onPinchEnd(this);
		}
		pointerIdA = INVALID_POINTER_ID;
		pointerIdB = INVALID_POINTER_ID;
	}

	/** Latches the first two pointers other than excludedPointerId, which is set on the one lifting. */
	private boolean latchPointers(MotionEvent event, int excludedPointerId)
	{
		pointerIdA = INVALID_POINTER_ID;
		pointerIdB = INVALID_POINTER_ID;

		for (int index = 0; index < event.getPointerCount(); ++index)
		{
			final int pointerId = event.getPointerId(index);
			if (pointerId == excludedPointerId)
			{
				continue;
			}
			if (pointerIdA == INVALID_POINTER_ID)
			{
				pointerIdA = pointerId;
			}
			else
			{
				pointerIdB = pointerId;
				break;
			}
		}

		return isTracking();
	}

	private float computeSpan(MotionEvent event)
	{
		final int indexA = event.findPointerIndex(pointerIdA);
		final int indexB = event.findPointerIndex(pointerIdB);
		if (indexA < 0 || indexB < 0)
		{
			return currentSpan;
		}

		final float dx = event.getX(indexA) - event.getX(indexB);
		final float dy = event.getY(indexA) - event.getY(indexB);
		return (float) Math.sqrt(dx * dx + dy * dy);
	}
}
