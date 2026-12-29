import { useState, type FormEvent } from 'react';
import kinoRoll from '../assets/kino-roll-light.png';
import { InstallApp } from '../components/InstallApp';
import { readLastRoll, type LastRoll } from '../state/lastRoll';

/** A roll code is six characters; the slug alphabet has no 0, O, 1, I or L. */
export const ROLL_CODE_LENGTH = 6;
const ROLL_CODE = /^[23456789A-HJKMNP-Z]{6}$/;

/** Uppercase, no spaces: what a guest types off a card becomes what the URL wants. */
export function normaliseRollCode(raw: string): string {
  return raw.replace(/\s+/g, '').toUpperCase().slice(0, ROLL_CODE_LENGTH);
}

export function isRollCode(code: string): boolean {
  return ROLL_CODE.test(code);
}

export interface LandingPageProps {
  /** Where the code goes; defaults to a full navigation to `/r/<CODE>`. */
  onOpen?(slug: string): void;
  lastRoll?: LastRoll | null;
}

/** `/` — the app's start page. One field, one button, one line. */
export function LandingPage({ onOpen, lastRoll = readLastRoll() }: LandingPageProps) {
  const [code, setCode] = useState('');
  const [error, setError] = useState('');
  const open = onOpen ?? ((slug: string) => window.location.assign(`/r/${encodeURIComponent(slug)}`));

  const submit = (event: FormEvent<HTMLFormElement>): void => {
    event.preventDefault();
    const slug = normaliseRollCode(code);
    if (!isRollCode(slug)) {
      setError('A roll code is 6 letters and digits.');
      return;
    }
    setError('');
    open(slug);
  };

  return (
    <main className="k-gate k-landing">
      <img className="k-mark" src={kinoRoll} alt="KINO Roll" />
      <h1>Open a roll</h1>
      {/* What the field wants, before it is tapped. The rule was only ever
          stated in the error a guest had to earn by getting it wrong. */}
      <p className="k-gate-lede">Six letters and digits, from the camera or the card.</p>
      <form onSubmit={submit}>
        {/* No `autoFocus`. On a small Android the keyboard it summons
            covers "Scan the code on the camera to join" — the line that
            tells a guest who has no code what to do instead. The field is
            the first thing on the page; tapping it is one tap. */}
        <label htmlFor="roll-code">Roll code</label>
        <input
          id="roll-code"
          name="code"
          type="text"
          inputMode="text"
          autoCapitalize="characters"
          autoComplete="off"
          spellCheck={false}
          maxLength={ROLL_CODE_LENGTH}
          value={code}
          onChange={(event) => setCode(normaliseRollCode(event.target.value))}
          required
        />
        <button type="submit" className="k-save">Open roll</button>
      </form>
      {error === '' ? null : <p className="k-gate-error" role="alert">{error}</p>}
      {/* The roll this phone was last in: the likeliest reason to be here,
          so it is a key under the plate and not a link under everything. */}
      {lastRoll === null ? null : (
        <a className="k-landing-back" href={`/r/${encodeURIComponent(lastRoll.slug)}`}>
          <span>Back to {lastRoll.title.trim() === '' ? lastRoll.slug : lastRoll.title}</span>
        </a>
      )}
      <p className="k-gate-foot">Or scan the code on the camera.</p>
      {/* The floor of the page: what is not a guest's business sits at the
          bottom edge, so the screen is used top to bottom. */}
      <footer className="k-gate-floor">
        <p>
          Hosting? <a className="k-landing-host" href="/host/new">Start a roll</a> ·{' '}
          <a className="k-landing-host" href="/host">Host sign-in</a>
        </p>
        <InstallApp />
      </footer>
    </main>
  );
}
