import * as React from 'react';

// Grace period added on top of the sensor's reading interval before it is treated as offline.
export const OFFLINE_GRACE_PERIOD_MS = 10000;

// Parses the backend card format 'd-m-Y H:i:s' (e.g. 02-12-2026 14:05:33) as local time.
export function parseCardUpdatedAt(updatedAt: string): Date | null {
    const match = /^(\d{2})-(\d{2})-(\d{4}) (\d{2}):(\d{2}):(\d{2})$/.exec(updatedAt?.trim() ?? '');
    if (match) {
        const [, d, m, y, h, i, s] = match.map(Number);
        return new Date(y, m - 1, d, h, i, s);
    }

    const fallback = new Date(updatedAt);
    return isNaN(fallback.getTime()) ? null : fallback;
}

// A sensor is offline if its most recent reading is older than readingInterval (ms) + grace period.
export function isSensorOffline(updatedAts: string[], readingInterval?: number | null): boolean {
    if (!readingInterval || readingInterval <= 0) {
        return false;
    }

    const latest = updatedAts
        .map(parseCardUpdatedAt)
        .filter((d): d is Date => d !== null)
        .reduce<number | null>((max, d) => (max === null || d.getTime() > max ? d.getTime() : max), null);

    if (latest === null) {
        return false;
    }

    return Date.now() - latest > readingInterval + OFFLINE_GRACE_PERIOD_MS;
}

export function OfflineBadge(): React.ReactElement {
    return (
        <span
            className="badge badge-pill badge-dark mt-1"
            style={{ fontSize: '0.6rem', letterSpacing: '0.05em' }}
            title="No update received within the sensor's reading interval plus 10 seconds"
        >
            <i className="fas fa-plug fa-xs mr-1" />
            OFFLINE
        </span>
    );
}
