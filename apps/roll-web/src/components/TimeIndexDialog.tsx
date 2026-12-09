import { useRef } from 'react';
import type { DayMark } from '../feed/stream';
import { useFocusTrap } from '../hooks/useFocusTrap';

/**
 * The time index: every loaded hour, grouped by day, as jump targets.
 *
 * Mounted only while open. It claims `role="dialog" aria-modal="true"`, so
 * `useFocusTrap` makes it behave like one; Escape closes it.
 */
export function TimeIndexDialog({
  days,
  currentHourKey,
  onJump,
  onClose,
}: {
  days: readonly DayMark[];
  /** The hour the guest is in now, for `aria-current`. */
  currentHourKey: string | undefined;
  /** Jump to this stream index. The caller closes the dialog. */
  onJump: (index: number) => void;
  onClose: () => void;
}) {
  const indexRef = useRef<HTMLDivElement>(null);
  useFocusTrap(indexRef, true, onClose);

  return (
    <div
      ref={indexRef}
      className="k-index"
      role="dialog"
      aria-modal="true"
      aria-label="Jump to a time"
      tabIndex={-1}
    >
      <button type="button" className="k-veil" aria-label="Close" onClick={onClose} />
      <div className="k-index-body">
        {days.map((day) => (
          <section key={day.key} className="k-index-day">
            <h2>{day.label}</h2>
            <div className="k-index-hours">
              {day.hours.map((hour) => (
                <button
                  key={hour.key}
                  type="button"
                  aria-current={hour.key === currentHourKey}
                  onClick={() => onJump(hour.index)}
                >
                  {hour.label}
                </button>
              ))}
            </div>
          </section>
        ))}
        <p className="k-index-note">More hours appear as you scroll further back.</p>
      </div>
    </div>
  );
}
