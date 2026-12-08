// Bundle entry: re-exports the CodeMirror 6 modules the framework uses
// on window.CM. Browser scripts call `CM.EditorView`, `CM.EditorState`,
// and so on. Built by tools/build_cm6.py from the versions pinned in
// package-lock.json beside this file.
import {EditorState, Compartment, StateField, StateEffect}
    from "@codemirror/state";
import {EditorView, keymap, lineNumbers, highlightActiveLine,
        highlightActiveLineGutter, drawSelection, dropCursor,
        rectangularSelection, crosshairCursor, gutter, GutterMarker,
        Decoration, ViewPlugin, WidgetType}
    from "@codemirror/view";
import {defaultKeymap, history, historyKeymap, indentWithTab}
    from "@codemirror/commands";
import {searchKeymap, highlightSelectionMatches}
    from "@codemirror/search";
import {indentOnInput, indentUnit, syntaxHighlighting,
        defaultHighlightStyle, bracketMatching, foldGutter,
        foldKeymap}
    from "@codemirror/language";
import {autocompletion, completionKeymap, closeBrackets,
        closeBracketsKeymap}
    from "@codemirror/autocomplete";
import {linter, lintGutter, setDiagnostics, diagnosticCount}
    from "@codemirror/lint";
import {oneDark} from "@codemirror/theme-one-dark";
// Vim keys, for whoever turns them on. `vim()` is the extension and
// goes first in an editor's extensions; `Vim` is its API (ex commands,
// mappings); `getCM` gives the adapter whose `state.vim` says which
// mode the editor is in.
import {vim, Vim, getCM} from "@replit/codemirror-vim";

window.CM = {
  EditorState, EditorView, Compartment, StateField, StateEffect,
  keymap, lineNumbers, highlightActiveLine,
  highlightActiveLineGutter, drawSelection, dropCursor,
  rectangularSelection, crosshairCursor, gutter, GutterMarker,
  Decoration, ViewPlugin, WidgetType,
  defaultKeymap, history, historyKeymap, indentWithTab,
  searchKeymap, highlightSelectionMatches,
  indentOnInput, indentUnit, syntaxHighlighting, defaultHighlightStyle,
  bracketMatching, foldGutter, foldKeymap,
  autocompletion, completionKeymap, closeBrackets,
  closeBracketsKeymap,
  linter, lintGutter, setDiagnostics, diagnosticCount,
  oneDark,
  vim, Vim, getCM,
};
