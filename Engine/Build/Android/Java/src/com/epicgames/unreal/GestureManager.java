// Copyright Epic Games, Inc. All Rights Reserved.

package com.epicgames.unreal;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.view.GestureDetector;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.ViewConfiguration;

/**
 * Manages Android gesture recognition and forwards events to C++ via JNI.
 * Wraps GestureDetector, ScaleGestureDetector, and a custom RotationGestureDetector.
 */
public class GestureManager implements
		GestureDetector.OnGestureListener,
		ScaleGestureDetector.OnScaleGestureListener,
		RotationGestureDetector.OnRotationGestureListener
{
	private static final Logger Log = new Logger("UE", "GestureManager");

	// Gesture types (must match EGestureEvent in GenericApplicationMessageHandler.h)
	private static final int GESTURE_NONE      = 0;
	private static final int GESTURE_SCROLL    = 1;
	private static final int GESTURE_MAGNIFY   = 2;
	private static final int GESTURE_SWIPE     = 3;
	private static final int GESTURE_ROTATE    = 4;
	private static final int GESTURE_LONGPRESS = 5;
	private static final int GESTURE_PAN       = 6;
	private static final int GESTURE_TAP       = 7;
	private static final int GESTURE_FLICK     = 8;

	private static final int INVALID_POINTER_ID = -1;

	private static native void nativeGestureBegin(int deviceId, int gestureType, float deltaX, float deltaY);
	private static native void nativeGestureUpdate(int deviceId, int gestureType, float deltaX, float deltaY);
	private static native void nativeGestureEnd(int deviceId, int gestureType, float deltaX, float deltaY);

	private final GestureDetector gestureDetector;
	private final ScaleGestureDetector scaleGestureDetector;
	private final RotationGestureDetector rotationGestureDetector;

	private final Handler longPressHandler;
	private final Runnable longPressRunnable;
	private final int longPressTimeoutMs;
	private final float touchSlopSquared;

	private boolean bIsPanning = false;
	private boolean bIsLongPressing = false;

	/** First pointer of the current touch stream and where it landed; pan and long press both track it. */
	private int firstPointerId = INVALID_POINTER_ID;
	private float firstPointerDownX = 0.0f;
	private float firstPointerDownY = 0.0f;

	/** Last sample of the pointer driving the pan, used to derive per-event deltas. */
	private float panLastX = 0.0f;
	private float panLastY = 0.0f;

	/** Set once a second finger has been down, after which we drive the pan instead of GestureDetector. */
	private boolean bMultiTouchStream = false;

	/** A long press is queued on longPressHandler and can still be cancelled. */
	private boolean bLongPressPending = false;

	/** ScaleGestureDetector ended the pinch only because the pointer set changed, so the next begin continues it. */
	private boolean bScaleReconfiguring = false;

	/** Android device ID of the most recent MotionEvent, forwarded to C++ for input device mapping. */
	private int lastDeviceId = 0;

	/** Current pointer count from the most recent MotionEvent, used to gate single-finger gestures. */
	private int lastPointerCount = 0;

	/** Masked action of the most recent MotionEvent. */
	private int lastAction = MotionEvent.ACTION_CANCEL;

	/** Lets onScaleEnd tell a change in the pointer set from the real end of a pinch. */
	private int remainingPointerCount = 0;

	public GestureManager(Context context)
	{
		gestureDetector = new GestureDetector(context, this);

		// GestureDetector suppresses scroll and fling for the rest of the stream once its own long
		// press fires, so time the long press here instead.
		gestureDetector.setIsLongpressEnabled(false);

		scaleGestureDetector = new ScaleGestureDetector(context, this);
		scaleGestureDetector.setQuickScaleEnabled(false);
		rotationGestureDetector = new RotationGestureDetector(this);

		longPressTimeoutMs = ViewConfiguration.getLongPressTimeout();
		float touchSlop = ViewConfiguration.get(context).getScaledTouchSlop();
		touchSlopSquared = touchSlop * touchSlop;

		longPressHandler = new Handler(Looper.getMainLooper());
		longPressRunnable = new Runnable()
		{
			@Override
			public void run()
			{
				onLongPressTimeout();
			}
		};
	}

	/** Feed a MotionEvent from GameActivity.onTouchEvent. */
	public void onTouchEvent(MotionEvent event)
	{
		lastDeviceId = event.getDeviceId();
		lastPointerCount = event.getPointerCount();
		lastAction = event.getActionMasked();

		// ACTION_POINTER_UP still reports the departing pointer, so discount it.
		remainingPointerCount = (lastAction == MotionEvent.ACTION_POINTER_UP) ? lastPointerCount - 1 : lastPointerCount;

		updateTouchStreamState(event);

		// Two-finger detectors first so they get priority. Both ScaleGestureDetector
		// and RotationGestureDetector can fire simultaneously (matching iOS behavior).
		scaleGestureDetector.onTouchEvent(event);

		// A swallowed onScaleEnd with no re-begin behind it means the pinch really did finish.
		if (bScaleReconfiguring && !scaleGestureDetector.isInProgress())
		{
			bScaleReconfiguring = false;
			nativeGestureEnd(lastDeviceId, GESTURE_MAGNIFY, 1.0f, 0.0f);
		}

		rotationGestureDetector.onTouchEvent(event);

		// Only feed GestureDetector (single-finger: tap, pan, fling) when
		// no two-finger gesture is active, to prevent it from interfering with pinch/rotate.
		if (!scaleGestureDetector.isInProgress() && !rotationGestureDetector.isInProgress())
		{
			gestureDetector.onTouchEvent(event);
		}

		// Drive the pan from its own pointer so a drag survives a pinch or rotate; iOS pan tracks
		// the touch it started on rather than failing when others arrive.
		if (bMultiTouchStream && lastAction == MotionEvent.ACTION_MOVE)
		{
			updateLatchedPan(event);
		}

		if (lastAction == MotionEvent.ACTION_POINTER_DOWN && bIsLongPressing)
		{
			endLongPress();
		}

		if (lastAction == MotionEvent.ACTION_POINTER_UP || lastAction == MotionEvent.ACTION_UP
			|| lastAction == MotionEvent.ACTION_CANCEL)
		{
			endGesturesForLiftedPointer(event);
		}
	}

	/** Tracks the latched pointer and the queued long press across the current touch stream. */
	private void updateTouchStreamState(MotionEvent event)
	{
		switch (lastAction)
		{
		case MotionEvent.ACTION_DOWN:
			firstPointerId = event.getPointerId(0);
			firstPointerDownX = event.getX(0);
			firstPointerDownY = event.getY(0);
			bMultiTouchStream = false;
			bLongPressPending = true;
			longPressHandler.postDelayed(longPressRunnable, longPressTimeoutMs);
			break;

		case MotionEvent.ACTION_POINTER_DOWN:
			bMultiTouchStream = true;
			cancelPendingLongPress();
			break;

		case MotionEvent.ACTION_MOVE:
			if (bLongPressPending && hasMovedBeyondSlop(event))
			{
				cancelPendingLongPress();
			}
			break;

		case MotionEvent.ACTION_UP:
		case MotionEvent.ACTION_CANCEL:
			cancelPendingLongPress();
			break;

		default:
			break;
		}
	}

	/** True once the latched pointer has travelled far enough to rule out a tap or long press. */
	private boolean hasMovedBeyondSlop(MotionEvent event)
	{
		int pointerIndex = event.findPointerIndex(firstPointerId);
		if (pointerIndex < 0)
		{
			return true;
		}

		float deltaX = event.getX(pointerIndex) - firstPointerDownX;
		float deltaY = event.getY(pointerIndex) - firstPointerDownY;
		return ((deltaX * deltaX) + (deltaY * deltaY)) > touchSlopSquared;
	}

	private void cancelPendingLongPress()
	{
		if (bLongPressPending)
		{
			bLongPressPending = false;
			longPressHandler.removeCallbacks(longPressRunnable);
		}
	}

	/** Runs once the latched pointer has been held still past the long press timeout. */
	private void onLongPressTimeout()
	{
		bLongPressPending = false;

		if (bMultiTouchStream || firstPointerId == INVALID_POINTER_ID)
		{
			return;
		}

		bIsLongPressing = true;
		nativeGestureBegin(lastDeviceId, GESTURE_LONGPRESS, firstPointerDownX, firstPointerDownY);
	}

	/** Starts a pan on the latched pointer, ending a long press that it grew out of. */
	private void startPan(float x, float y, float deltaX, float deltaY)
	{
		if (bIsLongPressing)
		{
			endLongPress();
		}

		bIsPanning = true;
		panLastX = x;
		panLastY = y;
		nativeGestureBegin(lastDeviceId, GESTURE_PAN, deltaX, deltaY);
	}

	/**
	 * Updates a pan already under way from its latched pointer while other fingers are down. A pan
	 * cannot start here: the fingers of a pinch or rotate would read as one, as they do on iOS.
	 */
	private void updateLatchedPan(MotionEvent event)
	{
		if (!bIsPanning || firstPointerId == INVALID_POINTER_ID)
		{
			return;
		}

		int pointerIndex = event.findPointerIndex(firstPointerId);
		if (pointerIndex < 0)
		{
			return;
		}

		float x = event.getX(pointerIndex);
		float y = event.getY(pointerIndex);

		// Last minus current matches the distanceX/distanceY convention of GestureDetector.onScroll.
		nativeGestureUpdate(lastDeviceId, GESTURE_PAN, panLastX - x, panLastY - y);
		panLastX = x;
		panLastY = y;
	}

	private void endPan()
	{
		bIsPanning = false;
		nativeGestureEnd(lastDeviceId, GESTURE_PAN, 0.0f, 0.0f);
	}

	private void endLongPress()
	{
		bIsLongPressing = false;
		nativeGestureEnd(lastDeviceId, GESTURE_LONGPRESS, 0.0f, 0.0f);
	}

	/** Ends pan and long press when the pointer driving them lifts, leaving other fingers alone. */
	private void endGesturesForLiftedPointer(MotionEvent event)
	{
		boolean bLatchedPointerLifted = lastAction != MotionEvent.ACTION_POINTER_UP
			|| event.getPointerId(event.getActionIndex()) == firstPointerId;
		if (!bLatchedPointerLifted)
		{
			return;
		}

		if (bIsPanning)
		{
			endPan();
		}
		if (bIsLongPressing)
		{
			endLongPress();
		}

		// Clearing the latch stops a leftover finger from picking up the pan mid-stream.
		firstPointerId = INVALID_POINTER_ID;
	}

	// --- GestureDetector.OnGestureListener ---

	@Override
	public boolean onDown(MotionEvent e)
	{
		return true;
	}

	@Override
	public void onShowPress(MotionEvent e)
	{
	}

	@Override
	public boolean onSingleTapUp(MotionEvent e)
	{
		// GestureDetector's tap suppression rode on the long press we disabled, and it is starved
		// during a pinch, so held and multi-touch releases would otherwise read as taps.
		if (lastPointerCount != 1 || bIsLongPressing || bMultiTouchStream)
		{
			return false;
		}

		nativeGestureBegin(lastDeviceId, GESTURE_TAP, e.getX(), e.getY());
		return true;
	}

	@Override
	public boolean onScroll(MotionEvent e1, MotionEvent e2, float distanceX, float distanceY)
	{
		// Pan is single-finger only; updateLatchedPan owns it once a second finger has joined.
		if (e2.getPointerCount() != 1 || bMultiTouchStream)
		{
			return false;
		}

		if (!bIsPanning)
		{
			startPan(e2.getX(0), e2.getY(0), distanceX, distanceY);
		}
		else
		{
			panLastX = e2.getX(0);
			panLastY = e2.getY(0);
			nativeGestureUpdate(lastDeviceId, GESTURE_PAN, distanceX, distanceY);
		}

		return true;
	}

	@Override
	public boolean onFling(MotionEvent e1, MotionEvent e2, float velocityX, float velocityY)
	{
		// Velocity is unreliable once multi-touch starved GestureDetector of events.
		if (lastPointerCount != 1 || bMultiTouchStream)
		{
			return false;
		}

		// End Pan before Flick so the engine doesn't see overlapping gestures.
		// GestureDetector fires onFling from inside onTouchEvent(ACTION_UP),
		// before our ACTION_UP handler has a chance to end Pan.
		if (bIsPanning)
		{
			endPan();
		}

		nativeGestureBegin(lastDeviceId, GESTURE_FLICK, velocityX, velocityY);
		return true;
	}

	@Override
	public void onLongPress(MotionEvent e)
	{
		// Unused: long press is timed on longPressHandler instead, see the constructor.
	}

	// --- ScaleGestureDetector.OnScaleGestureListener ---

	@Override
	public boolean onScaleBegin(ScaleGestureDetector detector)
	{
		float scaleFactor = detector.getScaleFactor();

		if (bScaleReconfiguring)
		{
			bScaleReconfiguring = false;
			nativeGestureUpdate(lastDeviceId, GESTURE_MAGNIFY, scaleFactor, 0.0f);
			return true;
		}

		nativeGestureBegin(lastDeviceId, GESTURE_MAGNIFY, scaleFactor, 0.0f);
		return true;
	}

	@Override
	public boolean onScale(ScaleGestureDetector detector)
	{
		float scaleFactor = detector.getScaleFactor();
		nativeGestureUpdate(lastDeviceId, GESTURE_MAGNIFY, scaleFactor, 0.0f);
		return true;
	}

	@Override
	public void onScaleEnd(ScaleGestureDetector detector)
	{
		// ScaleGestureDetector ends and restarts the pinch whenever a finger joins or leaves, which
		// would discard the accumulated scale; swallow that pair while two fingers remain.
		if (remainingPointerCount >= 2
			&& (lastAction == MotionEvent.ACTION_POINTER_DOWN || lastAction == MotionEvent.ACTION_POINTER_UP))
		{
			bScaleReconfiguring = true;
			return;
		}

		float scaleFactor = detector.getScaleFactor();
		nativeGestureEnd(lastDeviceId, GESTURE_MAGNIFY, scaleFactor, 0.0f);
	}

	// --- RotationGestureDetector.OnRotationGestureListener ---

	@Override
	public boolean onRotationBegin(RotationGestureDetector detector)
	{
		nativeGestureBegin(lastDeviceId, GESTURE_ROTATE, detector.getCumulativeRotation(), 0.0f);
		return true;
	}

	@Override
	public boolean onRotation(RotationGestureDetector detector)
	{
		nativeGestureUpdate(lastDeviceId, GESTURE_ROTATE, detector.getCumulativeRotation(), 0.0f);
		return true;
	}

	@Override
	public void onRotationEnd(RotationGestureDetector detector)
	{
		nativeGestureEnd(lastDeviceId, GESTURE_ROTATE, detector.getCumulativeRotation(), 0.0f);
	}
}
