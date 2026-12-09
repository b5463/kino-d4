import { useEffect } from 'react';

export interface LoadMoreAtEnd {
  /** The list being scrolled is the one `loadMore` extends. */
  active: boolean;
  /** The last rendered row is within reach of the end of what is loaded. */
  atEnd: boolean;
  hasMore: boolean;
  /** The last page that did not arrive, or null. */
  loadMoreError: Error | null;
  loadMore: () => Promise<void>;
}

/**
 * Ask for the next page when the guest reaches the end of the loaded ones.
 *
 * Stops after a failure. The effect used to depend on the whole feed object,
 * which is new on every render, and had no error condition: a page that failed
 * set `loadMoreError`, that re-rendered, and the re-render asked again, for as
 * long as the guest sat at the bottom. Offline or on a 429 that was a request
 * loop. After a failure the next request is the guest's, from "Try again";
 * its success clears the error and this takes over again.
 */
export function useLoadMoreAtEnd({ active, atEnd, hasMore, loadMoreError, loadMore }: LoadMoreAtEnd): void {
  useEffect(() => {
    if (active && atEnd && hasMore && loadMoreError === null) void loadMore().catch(() => {});
  }, [active, atEnd, hasMore, loadMore, loadMoreError]);
}
