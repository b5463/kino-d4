import { isIPv4, isIPv6 } from 'node:net';

/**
 * The form of a client address that counters, limits and maps key on.
 *
 * - IPv4 is returned unchanged.
 * - IPv4-mapped IPv6 (`::ffff:a.b.c.d`) is returned as `a.b.c.d`.
 * - Any other IPv6 address is returned as its /64, e.g. `2001:db8:1:2::/64`.
 *   A subscriber is routed a whole /64 or more, so the full address would give
 *   one client 2^64 keys. Groups are lower-case hex without leading zeros and
 *   are not zero-compressed: `::1` is `0:0:0:0::/64`.
 * - A zone id (`fe80::1%eth0`) is dropped.
 * - Anything that does not parse is returned as it came.
 */
export function addressKey(ip: string): string {
  if (isIPv4(ip)) return ip;

  const zone = ip.indexOf('%');
  const bare = zone === -1 ? ip : ip.slice(0, zone);
  if (!isIPv6(bare)) return ip;

  const groups = expandIpv6(bare);
  if (groups === null) return ip;

  const [g0, g1, g2, g3, g4, g5, g6, g7] = groups as [
    number, number, number, number, number, number, number, number,
  ];
  if (g0 === 0 && g1 === 0 && g2 === 0 && g3 === 0 && g4 === 0 && g5 === 0xffff) {
    return `${g6 >> 8}.${g6 & 0xff}.${g7 >> 8}.${g7 & 0xff}`;
  }
  return `${[g0, g1, g2, g3].map((group) => group.toString(16)).join(':')}::/64`;
}

/** The eight 16-bit groups of a valid IPv6 address, or null. */
function expandIpv6(address: string): number[] | null {
  const halves = address.split('::');
  if (halves.length > 2) return null;

  const head = groupsOf(halves[0] ?? '');
  const tail = groupsOf(halves[1] ?? '');
  if (head === null || tail === null) return null;

  if (halves.length === 1) return head.length === 8 ? head : null;
  const gap = 8 - head.length - tail.length;
  if (gap < 1) return null;
  return [...head, ...Array.from({ length: gap }, () => 0), ...tail];
}

/** One side of a `::`: hex groups, with a trailing dotted quad as two groups. */
function groupsOf(part: string): number[] | null {
  if (part === '') return [];
  const groups: number[] = [];
  for (const piece of part.split(':')) {
    if (piece.includes('.')) {
      if (!isIPv4(piece)) return null;
      const [a, b, c, d] = piece.split('.').map(Number) as [number, number, number, number];
      groups.push((a << 8) | b, (c << 8) | d);
    } else {
      if (!/^[0-9a-fA-F]{1,4}$/.test(piece)) return null;
      groups.push(Number.parseInt(piece, 16));
    }
  }
  return groups;
}
