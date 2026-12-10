import { useEffect } from 'react';

/**
 * The status-bar colour on the host pages. Since 0.7 the host page is the
 * camera's blue page, as the guest pages are (`--k-ground`, K_GROUND); the hook
 * stays so a host colour can differ again without fighting the PWA layer, and
 * puts the tag back the way it found it on the way out.
 */
const HOST_THEME_COLOR = '#1a22e0';

export function useHostThemeColor(): void {
  useEffect(() => {
    /**
     * A tag of our own at the head of `<head>`, rather than an edit to the one
     * already there. The document's `theme-color` belongs to the guest app and
     * is rewritten from the manifest by `vite-plugin-pwa` — an edit to it gets
     * overwritten. A browser honours the FIRST applicable `theme-color`, so
     * prepending wins without touching anybody else's tag, and removing it on
     * the way out leaves the guest colour exactly as it was.
     */
    const tag = document.createElement('meta');
    tag.name = 'theme-color';
    tag.content = HOST_THEME_COLOR;
    tag.dataset.surface = 'host';
    document.head.prepend(tag);

    /**
     * And held there. The PWA layer rewrites the first `theme-color` in the
     * document from the manifest after startup — measured in dev: the tag
     * came back as the guest blue a moment after mount. Re-asserting is two
     * lines; guessing at the plugin's timing is not.
     */
    const keep = new MutationObserver(() => {
      if (tag.content !== HOST_THEME_COLOR) tag.content = HOST_THEME_COLOR;
    });
    keep.observe(tag, { attributes: true, attributeFilter: ['content'] });

    return () => {
      keep.disconnect();
      tag.remove();
    };
  }, []);
}
