// Cuts a download into the list's 8 MiB pieces, so each one is checked against its SHA-256 as soon as it is whole.
import { pieceCount, pieceRange } from "../shared/manifest.ts";

/** Bytes the worker owns; Response and WebCrypto take only ArrayBuffer-backed views, not shared memory. */
export type Bytes = Uint8Array<ArrayBuffer>;

export interface Piece {
  readonly index: number;
  readonly bytes: Bytes;
}

/** How a body ended against the listed size. Any `unchecked` bytes (a short last piece, or bytes past the size) mean it differs. */
export interface BodyEnd {
  readonly last: Piece | undefined;
  readonly unchecked: readonly Bytes[];
  readonly received: number;
}

/** Collects a body's chunks into whole pieces, starting at `firstPiece` (a resume). Bytes past the size are kept apart. */
export class PieceCutter {
  private index: number;
  private buffer: Bytes;
  private filled = 0;
  private readonly extra: Bytes[] = [];
  private received = 0;

  private readonly size: number;

  constructor(size: number, firstPiece: number) {
    this.size = size;
    this.index = firstPiece;
    this.buffer = this.nextBuffer();
  }

  /** Adds a chunk and returns the pieces it completed, in order. */
  push(chunk: Bytes): Piece[] {
    this.received += chunk.byteLength;
    const done: Piece[] = [];
    let at = 0;
    while (at < chunk.byteLength) {
      if (this.index >= pieceCount(this.size)) {
        this.extra.push(chunk.slice(at));
        break;
      }
      const take = Math.min(this.buffer.byteLength - this.filled, chunk.byteLength - at);
      this.buffer.set(chunk.subarray(at, at + take), this.filled);
      this.filled += take;
      at += take;
      if (this.filled === this.buffer.byteLength) {
        done.push(this.takePiece());
      }
    }
    return done;
  }

  /** Call once the body is over. An empty last piece (a 0-byte file) completes here. */
  end(): BodyEnd {
    const pending = this.index < pieceCount(this.size);
    const emptyLast = pending && this.buffer.byteLength === 0;
    const partial = pending && !emptyLast ? [this.buffer.subarray(0, this.filled)] : [];
    return {
      last: emptyLast ? this.takePiece() : undefined,
      unchecked: [...partial, ...this.extra],
      received: this.received,
    };
  }

  private takePiece(): Piece {
    const piece = { index: this.index, bytes: this.buffer };
    this.index += 1;
    this.buffer = this.nextBuffer();
    this.filled = 0;
    return piece;
  }

  private nextBuffer(): Bytes {
    if (this.index >= pieceCount(this.size)) {
      return new Uint8Array(0);
    }
    const { start, end } = pieceRange(this.size, this.index);
    return new Uint8Array(end - start);
  }
}

/** Joins byte arrays into one. */
export function concat(parts: readonly Bytes[]): Bytes {
  const out = new Uint8Array(parts.reduce((sum, part) => sum + part.byteLength, 0));
  let at = 0;
  for (const part of parts) {
    out.set(part, at);
    at += part.byteLength;
  }
  return out;
}
