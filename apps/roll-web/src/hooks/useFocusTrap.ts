import { useEffect, useRef, type RefObject } from 'react';

/**
 * What `role="dialog" aria-modal="true"` promises, for a panel that is a
 * child of the page it covers: focus in, focus trapped, focus restored.
 *
 * `aria-modal` tells assistive technology that everything outside the panel
 * is not there. Without this the focus stayed on the control that opened it,
 * which is outside: a screen reader user was left with a page that had been
 * declared hidden and a cursor sitting in the hidden part of it.
 *
 * `inert` on everything the panel is NOT is what makes "not there" true for
 * the tab order, the pointer AND the accessibility tree at once; a keydown
 * trap alone only covers the first. The panel sits inside the element it
 * covers, so that element cannot be the inert one; the panel's siblings are.
 * The keydown wrap only stops focus escaping into the browser chrome and
 * never coming back.
 *
 * The time index on the feed and the save sheet on the capture page each had
 * their own copy of this.
 */
export function useFocusTrap(
  panelRef: RefObject<HTMLElement | null>,
  active: boolean,
  onEscape: (event: KeyboardEvent) => void,
): void {
  // Read through a ref so a new closure per render does not re-run the trap
  // and throw focus back to the first control.
  const onEscapeRef = useRef(onEscape);
  onEscapeRef.current = onEscape;

  useEffect(() => {
    if (!active) return;
    const previouslyFocused = document.activeElement;
    const panel = panelRef.current;
    const behind =
      panel?.parentElement === null || panel?.parentElement === undefined
        ? []
        : [...panel.parentElement.children].filter(
            (child): child is HTMLElement => child instanceof HTMLElement && child !== panel,
          );
    for (const element of behind) element.setAttribute('inert', '');

    const focusables = (): HTMLElement[] =>
      panel === null
        ? []
        : [...panel.querySelectorAll<HTMLElement>('button:not([disabled]), a[href]')];

    // The first ACTION, not the veil: the veil is a close target that happens
    // to be first in the DOM, and landing on "Close" is not what opening a
    // panel means.
    const first = focusables().filter((element) => !element.classList.contains('k-veil'))[0];
    (first ?? panel)?.focus();

    const onKeyDown = (event: KeyboardEvent): void => {
      if (event.key === 'Escape') {
        onEscapeRef.current(event);
        return;
      }
      if (event.key !== 'Tab') return;
      const inPanel = focusables();
      if (inPanel.length === 0) return;
      const edge = event.shiftKey ? inPanel[0] : inPanel[inPanel.length - 1];
      if (document.activeElement === edge) {
        event.preventDefault();
        (event.shiftKey ? inPanel[inPanel.length - 1] : inPanel[0])?.focus();
      }
    };

    document.addEventListener('keydown', onKeyDown);
    return () => {
      document.removeEventListener('keydown', onKeyDown);
      for (const element of behind) element.removeAttribute('inert');
      if (previouslyFocused instanceof HTMLElement) previouslyFocused.focus();
    };
  }, [active, panelRef]);
}
