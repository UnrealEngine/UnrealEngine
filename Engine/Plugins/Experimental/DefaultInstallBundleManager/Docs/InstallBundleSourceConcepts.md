# Install Bundle Source Concepts

What the install bundle system is *trying* to do. The mechanics are in the code
and are not repeated here; this covers the intent, the expectations and the
invariants that reading any single function will not tell you.

---

## A bundle is a name, not a location

Callers ask for content by bundle name and expect it to become usable. They are
deliberately given no say in where it comes from, how it arrives, or whether it
was already present. That indirection is the point: the same game code has to
work on a platform where the content shipped inside the install, one where it is
patched down on first use, one where the platform's own store owns it, and one
where much of it is never resident at all and is served on demand. Everything
below follows from wanting that one name to stay stable while the delivery
underneath varies by platform, by storefront and by build.

---

## Several sources can represent the same bundle

A bundle is not owned by one source. Any number of sources may each hold a
representation of the same bundle, and the effective bundle is the combination
of everything all participating sources contribute for it. A request for the
bundle is not satisfied until every participating source has done its part.

Consequences that matter when reasoning about a problem:

- **A source contributing nothing for a bundle is legitimate.** Sources are
  enabled per platform and per distribution, so a bundle that is wholly handled
  by one source is still visible to the others, which correctly contribute
  nothing for it. An empty contribution is only a fault when *no* source
  contributes anything.
- **Correctness is a property of the configurations taken together.** Sources
  are expected to be complementary — each covering the part of the bundle it is
  responsible for — rather than overlapping or contradicting each other. Two
  sources both claiming the same content, and two sources each assuming the
  other provides it, are both configuration bugs, and neither source can detect
  either one on its own.
- **You cannot understand a bundle by looking at one source.** A single source's
  configuration tells you that source's contribution, not the bundle. Any
  question of the form "what does this bundle actually deliver here?" has to be
  answered across every source enabled for that platform.

---

## Subsets choose which form of a bundle is used

The same logical content frequently has more than one shippable form — for
example fully resident on disk, or resident only as a stub with the payload
fetched on demand. A subset is the selection of which of those forms is actually
used at runtime.

The expectations, in order of importance:

- **A subset selects a representation, not a quantity.** Different subsets
  deliver *different files* — that is the entire point of having them — but the
  content those files make available to the game is meant to be equivalent.
  Choosing a subset chooses how a bundle's content is delivered, not how much of
  it the player ends up with. If two subsets of a bundle leave the game with
  materially different content, the mechanism is being used for something it was
  not designed for.
- **Every participating source must honour the same selection.** The selection
  is made once, for the bundle, and each source is expected to apply it to its
  own contribution. How it does so is its own business: a source that can ask
  for content by subset may simply never request the other forms, while one that
  is handed everything the bundle covers has to exclude the forms it did not
  select. Both are honouring the same selection, and the end result must be the
  same. A source that ignores the selection, or interprets it differently from
  its peers, breaks the bundle even though nothing about that source looks wrong
  in isolation.
- **A file that belongs to the bundle but not to the selected subset is
  discarded.** Which bundle a file belongs to is settled first; the subset then
  decides whether that file is actually used. A file that fails the subset is
  dropped outright and is not returned by the source. In particular it must not
  escape to some other bundle that would otherwise have claimed it — losing a
  file to a different bundle because a subset excluded it is always a bug, and a
  quiet one, since the file still ships and simply arrives under the wrong name.
- **No definition for a selected subset means "nothing here", not
  "everything here".** If a source has no definition for the selected subset,
  the correct reading is that none of that source's content belongs to that
  subset — usually because a different source serves that form. It must
  therefore contribute nothing for it. The opposite reading is tempting and is
  always wrong: it quietly delivers the form that was explicitly not selected,
  and only on the sources that got it wrong, so the same configuration produces
  different content depending on which source you look at.
- **Selecting no subset at all is not the same as selecting one that excludes
  everything.** A bundle that defines no subsets, or for which no selection was
  made, is delivered in full and no subset filtering applies. That is the
  ordinary default rather than a degenerate subset selection, and the two should
  not share a diagnosis: one is a bundle behaving normally, the other is a
  bundle that has been configured down to nothing.
- **A selection that resolves to nothing mountable is a configuration problem,
  and it should be visible.** A bundle that ends up with no content because of
  how its subsets were configured is a mistake, not a legitimate state. It must
  be traceable back to the subset selection that caused it rather than
  presenting as a bundle that mysteriously has no files — that failure mode
  surfaces far from its cause, usually as content missing at runtime long after
  install finished "successfully".

---

## Standing expectations

- The selection is expected to be settled before a source enumerates its
  content, and to stay fixed from then on. It is a property of the installed
  shape of the game, not something intended to be flipped underneath a running
  session.
- Which sources participate in a bundle is a deployment decision, made by the
  people configuring a platform or a storefront. It is not a gameplay decision
  and callers must never be written to depend on it.
- Silence is the failure mode to design against. Nearly every bug in this area
  is a bundle that installed without error and delivered less than intended, so
  states that "succeeded but produced nothing" are worth reporting even when
  they are not errors.
