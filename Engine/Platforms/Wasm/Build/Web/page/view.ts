// Puts the page's state on screen: the cover, its steps and bar, the cards, the hint and the toast. It only writes the
// elements of index.html it is given; what to show is decided elsewhere.
import type { StopKind } from "./capabilities.ts";
import { STEPS, coverOpaque, type CoverState, type Steps, type Progress } from "./cover.ts";
import type { HintView } from "./input.ts";
import type { Translate } from "./messages.ts";

export interface Card {
  readonly title: string | null;
  readonly text: string;
  /** A stop that is the browser's, GPU's, device's, site's or the file's: the card sits in the cover's middle. */
  readonly unsupported: StopKind | null;
}

/** The end card: the engine's own message, why it ended, and the project's end link. */
export interface EndCard {
  readonly title: string | null;
  readonly sub: string | null;
  readonly why: string | null;
  readonly link: { readonly href: string; readonly text: string } | null;
}

/** Shows the toast this long unless the player closes it. */
const TOAST_MS = 10_000;
const FADE_MS = 600;

export class PageView {
  private readonly el: (id: string) => HTMLElement;

  private readonly doc: Document;
  private readonly t: Translate;
  private readonly after: (ms: number, run: () => void) => void;

  constructor(doc: Document, t: Translate, after: (ms: number, run: () => void) => void) {
    this.doc = doc;
    this.t = t;
    this.after = after;
    this.el = (id) => {
      const found = doc.getElementById(id);
      if (!found) throw new Error(`index.html has no #${id}`);
      return found;
    };
    for (const node of doc.querySelectorAll("[data-i18n]")) node.textContent = t(node.textContent);
    this.el("steps").replaceChildren(...STEPS.map(([id, label]) => this.stepRow(id, label)));
  }

  private stepRow(id: string, label: string): HTMLElement {
    const li = this.doc.createElement("li");
    li.id = "step-" + id;
    li.className = "pending";
    const name = this.doc.createElement("span");
    name.textContent = this.t(label);
    const detail = this.doc.createElement("span");
    detail.className = "detail";
    li.append(name, " ", detail);
    return li;
  }

  cover(state: CoverState, harness: boolean): void {
    const cover = this.el("cover");
    this.doc.body.dataset["cover"] = state;
    // An automated run has no cover; only its error card shows.
    if (harness) cover.hidden = state !== "failed";
    cover.classList.toggle("click", state === "click");
    if (!coverOpaque(state) || state === "ready" || state === "failed") cover.setAttribute("aria-busy", "false");
    if (state === "ready") this.doc.body.dataset["ready"] = "1";
  }

  /** The cover fades, then goes. */
  lift(): void {
    const cover = this.el("cover");
    cover.classList.add("lifting");
    this.after(FADE_MS, () => {
      if (this.doc.body.dataset["cover"] === "lifted") cover.hidden = true;
    });
    this.el("canvas").focus();
  }

  /** The cover comes back over the game (for a card, the end, or a GPU fallback's reload). */
  private coverBack(): HTMLElement {
    const cover = this.el("cover");
    cover.hidden = false;
    cover.classList.remove("lifting", "click");
    this.el("hint").hidden = true;
    return cover;
  }

  /** A GPU fallback reloads the page: the cover says why. */
  restarting(text: string): void {
    this.coverBack();
    this.el("progress-text").textContent = text;
  }

  /** ue-start=click: the cover takes the keyboard focus, and a click, Enter or Space starts the game. */
  awaitClick(start: () => void): void {
    const cover = this.el("cover");
    cover.tabIndex = 0;
    cover.focus();
    cover.addEventListener("click", start, { once: true });
    cover.addEventListener("keydown", (event) => {
      if (event.key !== "Enter" && event.key !== " ") return;
      event.preventDefault();
      start();
    });
  }

  progress(p: Progress): void {
    this.el("progress-text").textContent = this.t(p.text);
    this.el("bar").style.width = (p.bar * 100).toFixed(1) + "%";
    this.el("progressbar").setAttribute("aria-valuenow", String(Math.round(p.bar * 100)));
  }

  steps(steps: Steps): void {
    for (const [id] of STEPS) {
      const li = this.el("step-" + id);
      li.className = steps[id].state;
      const detail = li.querySelector(".detail");
      if (detail) detail.textContent = steps[id].detail ? `(${steps[id].detail})` : "";
    }
  }

  notice(text: string, advice = false): void {
    const notice = this.el("notice");
    notice.textContent = notice.hidden ? text : `${notice.textContent} ${text}`;
    notice.hidden = false;
    notice.classList.toggle("advice", advice);
  }

  clearNotice(): void {
    this.el("notice").hidden = true;
    this.el("notice").textContent = "";
  }

  toast(text: string): void {
    const box = this.el("toast");
    this.el("toast-text").textContent = text;
    box.hidden = false;
    let open = true;
    const close = (): void => {
      if (!open) return;
      open = false;
      box.classList.add("leaving");
      this.after(400, () => {
        box.hidden = true;
        box.classList.remove("leaving");
      });
    };
    this.after(TOAST_MS, close);
    this.el("toast-close").onclick = close;
  }

  card(card: Card): void {
    const cover = this.coverBack();
    const error = this.el("error");
    if (card.title) this.el("error-title").textContent = card.title;
    this.el("error-text").textContent = card.text;
    if (card.unsupported) {
      cover.classList.add("unsupported");
      this.el("cover-title").after(error);
    }
    error.hidden = false;
  }

  updateCardText(text: string): void {
    this.el("error-text").textContent = text;
  }

  get cardText(): string {
    return this.el("error-text").textContent;
  }

  /** The other-browser buttons: copy this page's link, and get Chrome. */
  offerChrome(link: string, copy: (text: string) => Promise<void>): void {
    const button = this.el("error-copy");
    button.onclick = () => {
      copy(link).then(
        () => (button.textContent = this.t("Copied: paste it into Chrome")),
        () => (button.textContent = link),
      );
    };
    this.el("error-fix").hidden = false;
  }

  /** The report button and the line that says what a report holds; the line is the button's description. */
  reportButton(state: "offer" | "sending" | "sent" | "not-sent" | "hidden", note: string, send?: () => void): void {
    const button = this.el("report") as HTMLButtonElement;
    const line = this.el("report-note");
    button.hidden = line.hidden = state === "hidden";
    button.disabled = state === "sending" || state === "sent";
    const labels = {
      offer: "Send a report",
      sending: "Send a report",
      sent: "Report sent",
      "not-sent": "Report not sent",
      hidden: "",
    };
    button.textContent = this.t(labels[state]);
    line.textContent = note;
    if (send) button.onclick = send;
  }

  endCard(e: EndCard): void {
    if (e.title) this.el("ended-title").textContent = e.title;
    if (e.sub) this.el("ended-sub").textContent = e.sub;
    const why = this.el("ended-why");
    why.hidden = !e.why;
    why.textContent = e.why ?? "";
    const link = this.el("ended-link") as HTMLAnchorElement;
    if (e.link) {
      link.href = e.link.href;
      link.textContent = e.link.text;
    }
    link.hidden = !e.link;
    this.el("art").hidden = true;
    this.el("steps").hidden = true;
    this.el("ended").hidden = false;
    this.coverBack();
  }

  /** A link the game asked to open that the browser blocked as a popup: the player opens it. */
  openUrl(url: string): void {
    const bar = this.el("openurl");
    const a = this.doc.createElement("a");
    a.href = url;
    a.target = "_blank";
    a.rel = "noopener";
    a.textContent = `${this.t("Open the link")}: ${url}`;
    a.addEventListener("click", () => (bar.hidden = true));
    bar.replaceChildren(a);
    bar.hidden = false;
  }

  hintKeys(keys: readonly (readonly [string, string])[]): void {
    this.el("hint-keys").replaceChildren(
      ...keys.map(([key, label]) => {
        const span = this.doc.createElement("span");
        span.className = "key";
        const kbd = this.doc.createElement("kbd");
        kbd.textContent = key;
        span.append(kbd, this.doc.createTextNode(label));
        return span;
      }),
    );
  }

  hint(view: HintView, fresh: boolean): void {
    const hint = this.el("hint");
    hint.hidden = view.hidden;
    if (fresh) hint.classList.add("fresh");
    this.el("hint-sound").hidden = !view.soundPrompt;
    [...this.el("hint-keys").children].forEach((span, i) => {
      (span as HTMLElement).hidden = i >= view.keysShown;
      if (i === 0 && span.lastChild) span.lastChild.textContent = this.t(view.firstLabel);
    });
  }

  /** The start gate's wait: "Tap to start" and the link-preview line. */
  gateWaiting(on: boolean, line: string, notice: string): void {
    this.el("cover").classList.toggle("gate", on);
    this.el("progress-text").textContent = line;
    if (on) this.notice(notice);
    else this.clearNotice();
  }

  /** The intro shell's container; the default art steps back (and the loader too, when the shell asks). */
  shell(hideLoader: boolean): HTMLElement {
    this.el("art").classList.add("shell");
    if (hideLoader) {
      this.el("steps").hidden = true;
      this.el("loader").hidden = true;
    }
    return this.el("shell");
  }

  onButtons(reload: () => void, downloadLog: () => void): void {
    this.el("reload").onclick = reload;
    this.el("again").onclick = reload;
    this.el("log").onclick = downloadLog;
  }
}
