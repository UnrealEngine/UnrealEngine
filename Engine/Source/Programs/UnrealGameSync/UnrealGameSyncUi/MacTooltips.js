// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Present title tooltips explicitly in the native Mac host, using delegation so refreshed
// rows need no special setup.
(() => {
	const style = document.createElement("style");
	style.textContent = `
		#ugs-mac-tooltip {
			position: fixed; z-index: 10000; pointer-events: none;
			width: max-content; max-width: min(480px, calc(100vw - 24px)); max-height: calc(100vh - 24px);
			padding: 6px 9px; border: 1px solid var(--header-border, #666); border-radius: 4px;
			background: var(--menu-bg, #292929); color: var(--text, #f0f0f0);
			box-shadow: 0 3px 12px #0005; font: 12px/1.4 system-ui;
			white-space: pre-wrap; overflow-wrap: anywhere; overflow: hidden;
		}
		#ugs-mac-tooltip[hidden] { display: none; }
	`;
	document.head.appendChild(style);
	const tooltip = document.createElement("div");
	tooltip.id = "ugs-mac-tooltip";
	tooltip.setAttribute("role", "tooltip");
	tooltip.hidden = true;
	document.body.appendChild(tooltip);

	let owner = null;
	let title = "";
	let timer = null;
	let watchdog = null;
	let fromKeyboard = false;
	let x = 0;
	let y = 0;

	function targetFor(node) {
		const element = node instanceof Element ? node : null;
		// An explicit empty title suppresses an ancestor's tooltip, as in a normal browser.
		const target = element?.closest("[title]");
		return target && (target === owner || target.getAttribute("title")) ? target : null;
	}

	function hide() {
		clearTimeout(timer);
		clearInterval(watchdog);
		if (owner) {
			// Preserve a newer title if the UI updated this control while it was hovered.
			if (owner.getAttribute("title") === "") { owner.setAttribute("title", title); }
			const describedBy = (owner.getAttribute("aria-describedby") || "").split(/\s+/)
				.filter(id => id && id !== tooltip.id).join(" ");
			if (describedBy) { owner.setAttribute("aria-describedby", describedBy); }
			else { owner.removeAttribute("aria-describedby"); }
		}
		owner = null;
		fromKeyboard = false;
		title = "";
		tooltip.hidden = true;
	}

	function position() {
		const bounds = tooltip.getBoundingClientRect();
		const left = Math.max(12, Math.min(x + 12, window.innerWidth - bounds.width - 12));
		let top = y + 18;
		if (top + bounds.height > window.innerHeight - 12) { top = y - bounds.height - 12; }
		tooltip.style.left = `${left}px`;
		tooltip.style.top = `${Math.max(12, top)}px`;
	}

	function hover(target, keyboard = false) {
		if (target === owner) { fromKeyboard = keyboard; return; }
		hide();
		if (!target) { return; }
		owner = target;
		fromKeyboard = keyboard;
		title = target.getAttribute("title");
		// Suppress a second native tooltip; restore title on dismissal for other consumers.
		target.setAttribute("title", "");
		timer = setTimeout(() => {
			if (!owner?.isConnected) { hide(); return; }
			tooltip.textContent = title;
			tooltip.hidden = false;
			const describedBy = owner.getAttribute("aria-describedby");
			owner.setAttribute("aria-describedby", [describedBy, tooltip.id].filter(Boolean).join(" "));
			position();
		}, 400);
		// A background refresh can replace a hovered row without generating pointerout.
		watchdog = setInterval(() => {
			if (!owner?.isConnected) { hide(); return; }
			const updatedTitle = owner.getAttribute("title");
			if (updatedTitle === null) { hide(); return; }
			if (updatedTitle !== "") {
				title = updatedTitle;
				owner.setAttribute("title", "");
				tooltip.textContent = title;
				if (!tooltip.hidden) { position(); }
			}
		}, 100);
	}

	document.addEventListener("pointerover", event => {
		if (event.pointerType === "touch") { return; }
		x = event.clientX; y = event.clientY;
		hover(targetFor(event.target));
	}, true);
	document.addEventListener("pointermove", event => {
		if (fromKeyboard) { return; }
		x = event.clientX; y = event.clientY;
		if (!tooltip.hidden) { position(); }
	}, true);
	document.addEventListener("pointerout", event => {
		if (targetFor(event.relatedTarget) !== owner) { hide(); }
	}, true);
	document.addEventListener("focusin", event => {
		const target = targetFor(event.target);
		if (target) {
			const bounds = target.getBoundingClientRect();
			x = bounds.left; y = bounds.bottom;
		}
		hover(target, true);
	});
	document.addEventListener("focusout", hide);
	document.addEventListener("pointerdown", hide, true);
	document.addEventListener("scroll", () => {
		// Keyboard focus may scroll a control into view after focusin. Follow that control;
		// mouse tooltips dismiss on scrolling so they cannot linger over a different row.
		if (fromKeyboard && owner?.isConnected) {
			const bounds = owner.getBoundingClientRect();
			if (bounds.bottom > 0 && bounds.top < window.innerHeight && bounds.right > 0 && bounds.left < window.innerWidth) {
				x = bounds.left; y = bounds.bottom;
				if (!tooltip.hidden) { position(); }
				return;
			}
		}
		hide();
	}, true);
	document.addEventListener("keydown", event => { if (event.key === "Escape") { hide(); } }, true);
	document.addEventListener("visibilitychange", () => { if (document.hidden) { hide(); } });
	window.addEventListener("blur", hide);
	window.addEventListener("resize", hide);
})();
