import re

#-------------------------------------------------------------------------------
class _ViewWildcard(object):
    def __init__(self, view, *, allow_empty_wildcards=False, case_sensitive=False):
        self._src = view

        view = view.replace("\\", "/")

        # Rooted "dir/..." views can use prefix matching, which is faster than the regex
        self._prefix = None
        if not case_sensitive and view.startswith("//"):
            stem = view if view.endswith("/") else view[:-3] if view.endswith("/...") else None
            if stem and "*" not in stem and "..." not in stem:
                self._prefix = stem.lower()

        if view.endswith("/"):
            view += "\x01"
        elif view.endswith("/..."):
            view = view[:-3] + "\x01"

        rooted = view.startswith("//")

        regex = ""
        sep = ""
        for piece in (x for x in view.split("/") if x):
            regex += sep
            sep = "/"

            if piece == "..." and allow_empty_wildcards:
                regex += "(?:[^/]+/)*"
                sep = ""
                continue

            piece = piece.replace("...", "\x01")
            piece = piece.replace("*", "\x02")
            piece = re.escape(piece)
            piece = piece.replace("\x01", ".*")
            piece = piece.replace("\x02", "[^/]*")
            regex += piece

        regex = "//" + regex if rooted else regex
        regex = (regex or "^") + "$"
        flags = None if case_sensitive else re.IGNORECASE
        self._re = re.compile(regex, flags)

    def get_view(self):
        return self._src

    def get_prefix(self):
        return self._prefix

    def test(self, depot_path):
        return self._re.search(depot_path) is not None

#-------------------------------------------------------------------------------
class ViewFilter(object):
    class Query(object):
        def __init__(self, view_excludes):
            # Prefix matching is much faster than running every regex on every path
            self._prefixes = {}
            self._view_excludes = []
            for x in view_excludes:
                if prefix := x.get_prefix():
                    self._prefixes.setdefault(prefix, x.get_view())
                else:
                    self._view_excludes.append(x)

        def is_excluded(self, path):
            if self._prefixes:
                lower_path = path.lower()
                slash = lower_path.find("/", 2)
                while slash >= 0:
                    if view := self._prefixes.get(lower_path[:slash + 1]):
                        return view
                    slash = lower_path.find("/", slash + 1)
            return next((x.get_view() for x in self._view_excludes if x.test(path)), False)

    def __init__(self):
        self._excluded_views = set()
        self._query = None

    def get_query(self):
        if self._query:
            return self._query
        ret = [_ViewWildcard(x, allow_empty_wildcards=True) for x in self._excluded_views]
        self._query = ViewFilter.Query(ret)
        return self._query

    def add_exclude(self, view):
        self._query = None
        self._excluded_views.add(view)

    def remove_exclude(self, view):
        try:
            self._excluded_views.remove(view)
            self._query = None
            return True
        except KeyError:
            return False

    def read_excludes(self):
        yield from self._excluded_views
