<?php
declare(strict_types=1);

namespace App\Services\Device\Request;

use App\Builders\Device\Request\DevicePingRequestDTOBuilder;
use App\Builders\Device\Request\DeviceRequestEncapsulationBuilder;
use App\Entity\Device\Devices;
use App\Exceptions\Device\DeviceIPNotSetException;
use Symfony\Component\HttpFoundation\Response;
use Symfony\Contracts\HttpClient\Exception\TransportExceptionInterface;

readonly class DevicePingRequestHandler
{
    private const PING_ENDPOINT = 'ping';

    public function __construct(
        private DeviceRequestHandlerInterface $deviceRequestHandler,
        private DevicePingRequestDTOBuilder $devicePingRequestDTOBuilder,
    ) {}

    /**
     * @throws DeviceIPNotSetException
     * @throws TransportExceptionInterface
     */
    public function pingDevice(Devices $device): bool
    {
        $devicePingRequestDTO = $this->devicePingRequestDTOBuilder->buildPingRequestDTO();
        $deviceRequestEncapsulationDTO = DeviceRequestEncapsulationBuilder::buildDeviceRequestEncapsulation(
            $device,
            $devicePingRequestDTO,
            self::PING_ENDPOINT
        );

        try {
            $response = $this->deviceRequestHandler->handleDeviceRequest($deviceRequestEncapsulationDTO);

            // The HTTP client is lazy: connection errors are only raised here
            return $response->getStatusCode() === Response::HTTP_OK;
        } catch (TransportExceptionInterface) {
            return false;
        }
    }
}
