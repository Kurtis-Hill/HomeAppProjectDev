<?php

namespace App\Services\Sensor\OutOfBounds;

use App\Entity\Sensor\OutOfRangeRecordings\OutOfBoundsEntityInterface;
use App\Entity\Sensor\ReadingTypes\StandardReadingTypes\Analog;
use App\Entity\Sensor\ReadingTypes\StandardReadingTypes\Humidity;
use App\Entity\Sensor\ReadingTypes\StandardReadingTypes\Latitude;
use App\Entity\Sensor\ReadingTypes\StandardReadingTypes\StandardReadingSensorInterface;
use App\Entity\Sensor\ReadingTypes\StandardReadingTypes\Temperature;
use App\Services\Common\Client\HomeAppAlertClientInterface;
use Predis\Client;
use Throwable;

readonly class OutOfBoundsAlertHandler
{
    private const REDIS_KEY = 'out_of_bounds_alert_%s';

    private const DEFAULT_ALERT_TIMER_SECONDS = 3600;

    public function __construct(
        private HomeAppAlertClientInterface $homeAppAlertClient,
        private Client $redisClient,
        private string $env,
    ) {
    }

    public function handlerAlert(
        StandardReadingSensorInterface $standardReadingSensor,
        OutOfBoundsEntityInterface $outOfBoundsEntity,
    ): void {
        $redisKey = sprintf(self::REDIS_KEY, $outOfBoundsEntity->getBaseSensorReadingType()->getBaseReadingTypeID());
        if ($this->redisClient->exists($redisKey)) {
            return;
        }

        // The alert timer is how long to wait before alerting again for this reading type
        $alertTimerSeconds = $standardReadingSensor->getOutOfBoundsAlertTimer();
        if ($alertTimerSeconds <= 0) {
            $alertTimerSeconds = self::DEFAULT_ALERT_TIMER_SECONDS;
        }

        $currentReading = $outOfBoundsEntity->getSensorReading();

        $highReading = $standardReadingSensor->getHighReading();
        $lowReading = $standardReadingSensor->getLowReading();

        $isHighReading = $currentReading > $highReading;

        $readingTypeName = $standardReadingSensor::getReadingTypeName();

        $message = sprintf(
            "%s *Out of bounds alert: %s %s*\n"
            . ">%s *Sensor:* %s\n"
            . ">🏠 *Room:* %s\n"
            . ">📊 *Current reading:* `%s`\n"
            . ">🚧 *%s limit:* `%s`\n"
            . ">⏱️ *Alert timer:* no further alerts for %s",
            $isHighReading ? '🔺' : '🔻',
            ucfirst($readingTypeName),
            $isHighReading ? 'too high' : 'too low',
            $this->getReadingTypeEmoji($readingTypeName, $isHighReading),
            $standardReadingSensor->getSensor()->getSensorName(),
            $standardReadingSensor->getSensor()->getDevice()->getRoomObject()->getRoom(),
            $currentReading,
            $isHighReading ? 'High' : 'Low',
            $isHighReading ? $highReading : $lowReading,
            $this->formatDuration($alertTimerSeconds),
        );

        if ($this->env === 'test') {
            return;
        }

        // SET NX EX claims the key and starts the alert timer in one step, so two readings
        // processed at the same time can't both send an alert
        $claimed = $this->redisClient->set($redisKey, 1, 'EX', $alertTimerSeconds, 'NX');
        if ($claimed === null) {
            return;
        }

        try {
            $this->homeAppAlertClient->sendAlert($message);
        } catch (Throwable $e) {
            // Let the next out of bounds reading try again rather than staying quiet for the whole timer
            $this->redisClient->del([$redisKey]);
            throw $e;
        }
    }

    private function formatDuration(int $seconds): string
    {
        $hours = intdiv($seconds, 3600);
        $minutes = intdiv($seconds % 3600, 60);
        $remainingSeconds = $seconds % 60;

        $parts = [];
        if ($hours > 0) {
            $parts[] = $hours . 'h';
        }
        if ($minutes > 0) {
            $parts[] = $minutes . 'm';
        }
        if ($remainingSeconds > 0 || empty($parts)) {
            $parts[] = $remainingSeconds . 's';
        }

        return implode(' ', $parts);
    }

    private function getReadingTypeEmoji(string $readingTypeName, bool $isHighReading): string
    {
        return match ($readingTypeName) {
            Temperature::READING_TYPE => $isHighReading ? '🔥' : '🥶',
            Humidity::READING_TYPE => '💧',
            Analog::READING_TYPE => '🎛️',
            Latitude::READING_TYPE => '🧭',
            default => '📡',
        };
    }
}
