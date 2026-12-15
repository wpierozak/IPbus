#include <iostream>
#include "IPbusMaster.h"
#include <spdlog/spdlog.h>
#include <spdlog/fmt/fmt.h>
#include <sys/socket.h>
#include <sstream>
namespace ipbus
{

IPbusMaster::IPbusMaster(asio::io_context& ioContext, std::string address, uint16_t lport, uint16_t rport) : m_ioContext(ioContext),
                                                                                                              m_localPort(lport),
                                                                                                              m_remotePort(rport),
                                                                                                              m_ipAddress(address),
                                                                                                              m_localEndpoint(asio::ip::udp::v4(), m_localPort),
                                                                                                              m_remoteEndpoint(asio::ip::udp::endpoint(asio::ip::make_address(m_ipAddress), m_remotePort)),
                                                                                                              m_socket(ioContext),
                                                                                                              m_timer(ioContext)

{
  openSocket();
  intializeMutex(m_linkMutex);
  intializeMutex(m_receiveStatusMutex);
  checkStatus();
}

bool IPbusMaster::openSocket()
{
  spdlog::debug("Attempting to open socket...");
  m_socket.open(asio::ip::udp::v4());

  if (m_socket.is_open()) {
    spdlog::info("Socket at {}:{} successfully opened", m_ipAddress, m_remotePort);
    return true;
  } else {
    spdlog::error("Failed to open socket at {}:{}", m_ipAddress, m_localPort);
    return false;
  }
}

bool IPbusMaster::reopen()
{
  if (m_socket.is_open()) {
    spdlog::debug("Socket is already open.");
    return true;
  }
  spdlog::debug("Socket is not open. Attempting to reopen...");
  return openSocket(); // Reopen the socket if it is not open
}

size_t IPbusMaster::receive(char* destBuffer, size_t maxSize)
{
  try {
    spdlog::debug("Synchronous receiving...");

    m_receivedSize = 0;
    m_error = asio::error::would_block;
    m_receiveStatus = ReceiveStatus::Wait;

    m_socket.async_receive_from(
      asio::buffer(destBuffer, maxSize),
      m_remoteEndpoint,
      [this](const asio::error_code& ec, std::size_t length) { handleReceive(ec, length); });

    m_timer.expires_after(m_timeout);
    m_timer.async_wait([this](const asio::error_code&) { handleDeadline(); });

    int counter = 0;

    do {
      m_ioContext.run_one();
      counter++;
    } while (m_receiveStatus == ReceiveStatus::Wait);

    m_socket.cancel();
    while(m_ioContext.run_one() != 0) {counter++;}

    spdlog::debug("IO context called {} times", counter);
    m_ioContext.restart();

    return m_receivedSize;

  } catch (const asio::system_error& e) {
    spdlog::error("Receive error: {}", e.what());
    return 0;
  } catch (const std::exception& e) {
    spdlog::error("Error during receive operation: {}", e.what());
    return 0;
  } catch (...) {
    spdlog::error("An unknown error occurred during receive operation.");
    return 0;
  }
  return 0;
}

void IPbusMaster::handleReceive(const asio::error_code& ec, std::size_t length)
{
  pthread_mutex_lock(&m_receiveStatusMutex);
  if (m_receiveStatus == ReceiveStatus::Wait) 
  {
    spdlog::debug("Message received: {} bytes", length);

    m_error = ec;
    m_receivedSize = length;

    m_timer.cancel();
    m_receiveStatus = ReceiveStatus::Received;
  }
  pthread_mutex_unlock(&m_receiveStatusMutex);
}

void IPbusMaster::handleDeadline()
{
  pthread_mutex_lock(&m_receiveStatusMutex);

  if (m_receiveStatus == ReceiveStatus::Wait) {
    spdlog::error("Request has timed out");

    m_receiveStatus = ReceiveStatus::Expired;
  }

  m_timer.expires_at(std::chrono::steady_clock::time_point::max());

  pthread_mutex_unlock(&m_receiveStatusMutex);
}

bool IPbusMaster::checkStatus()
{
  pthread_mutex_lock(&m_linkMutex);
  m_isAvailable = false;

  try {
    spdlog::info("Checking status of device at {}:{}", m_ipAddress, m_remotePort);

    m_socket.send_to(asio::buffer(&m_status, sizeof(m_status)), m_remoteEndpoint);
    size_t bytes = receive((char*)&m_statusRespone, sizeof(m_statusRespone));

    if (m_error) {
      spdlog::error("{}", m_error.message());
    } else if (m_receiveStatus == ReceiveStatus::Expired) {
      spdlog::error("Status packet has not been received");
    } else if (bytes != sizeof(m_status)) {
      spdlog::error("Status packet is invalid - received {} (expected {})", bytes, sizeof(m_status));
    } else if (m_statusRespone.header != m_status.header) {
      spdlog::error("Received unexpected packet");
    } else {
      spdlog::info("Device at {}:{} is available.", m_ipAddress, m_remotePort);
      m_isAvailable = true;
    }

  } catch (const std::exception& e) {
    spdlog::error("Failed to check status of device at {}:{}: {}", m_ipAddress, m_remotePort, e.what());
    m_isAvailable = false;
  }

  RETURN_AND_RELEASE(m_linkMutex, m_isAvailable);
}

bool IPbusMaster::transceive(IPbusRequest& request, IPbusResponse& response)
{
  spdlog::debug("Transceiving...");
  if (m_isAvailable == false) {
    spdlog::error("Transceive: device at {}:{} is not available", m_ipAddress, m_remotePort);
  }

  pthread_mutex_lock(&m_linkMutex);

  if (request.getSize() <= 1) {
    spdlog::warn("Transceive: empty request");
    RETURN_AND_RELEASE(m_linkMutex, true);
  }

  size_t send_bytes = 0;

  try {
    send_bytes = m_socket.send_to(asio::buffer((char*)request.getBuffer(), request.getSize() * wordSize), m_remoteEndpoint);
  } catch (const std::exception& e) {
    spdlog::error("Transceive: sending packet to {}:{} failed: {}", m_ipAddress, m_remotePort, e.what());
    RETURN_AND_RELEASE(m_linkMutex, false);
  }
  spdlog::debug("Transceive: Sent {} bytes", send_bytes);
  if (send_bytes < request.getSize() * wordSize) {
    spdlog::error("Transceive: Sending packet to {}:{} failed: {} bytes were sent instead of {}", m_ipAddress, m_remotePort, send_bytes, request.getSize() * wordSize);
    RETURN_AND_RELEASE(m_linkMutex, false);
  }

  response.reset();
  size_t bytes_recevied = receive((char*)response.getBuffer(), maxPacket * wordSize);

  if (m_receiveStatus == ReceiveStatus::Expired) {
    RETURN_AND_RELEASE(m_linkMutex, false);
  }

  if (bytes_recevied == 64 && response[0] == m_status.header) {
    bytes_recevied = receive((char*)response.getBuffer(), maxPacket * wordSize);
  }

  if (bytes_recevied == 0) {
    spdlog::error("Transceive: Empty response from {}:{}", m_ipAddress, m_remotePort);
    RETURN_AND_RELEASE(m_linkMutex, false);
  } else if (bytes_recevied / wordSize > request.getExpectedResponseSize() || bytes_recevied % wordSize > 0) {
    spdlog::error("Transceive: Incorrect response from {}:{}: received {} bytes instead of {}", m_ipAddress, m_remotePort, bytes_recevied, request.getSize() * wordSize);
    RETURN_AND_RELEASE(m_linkMutex, false);
  } else if (response[0] != request[0]) {
    spdlog::error("Transceive: Invalid incoming packet header");
    RETURN_AND_RELEASE(m_linkMutex, false);
  } else {
    response.setSize(bytes_recevied / wordSize);

    spdlog::debug("Transceive: Processing response");
    bool result =  processResponse(request, response);

    if (!result) {
      spdlog::error("Transceive: Failed to process response");

      std::string reqString = "Request:\n";
      for (int i = 0; i < request.getSize(); i++) {
        reqString += fmt::format("{:08x}\n", request[i]);
      }

      spdlog::debug("{}", reqString);

      std::string resString = "Response:\n";
      for (int i = 0; i < response.getSize(); i++) {
        resString += fmt::format("{:08x}\n", response[i]);
      }

      spdlog::debug("{}", resString);
    }
    else{
      spdlog::debug("Transceive: Response processed successfully");
    }

    RETURN_AND_RELEASE(m_linkMutex, result);
  }
  RETURN_AND_RELEASE(m_linkMutex, false);
}

bool IPbusMaster::processResponse(IPbusRequest& request, IPbusResponse& response)
{
  uint16_t idxRequest = 1;
  uint16_t idxResponse = 1;

  for (uint16_t idx = 0; idx < request.getTransactionNumber(); idx++) {
    TransactionHeader* headerRequest = (TransactionHeader*)request.getBuffer() + (idxRequest++);
    TransactionHeader* headerResponse = (TransactionHeader*)response.getBuffer() + (idxResponse++);

    if (headerResponse->protocolVersion != 2 || headerResponse->transactionID != idx ||
        headerResponse->typeID != headerRequest->typeID) {

      spdlog::error(
        "Unexpected header for transaction {}: got {:08x}, expected {:08x}",
        idx, *reinterpret_cast<uint32_t*>(headerResponse), *reinterpret_cast<uint32_t*>(headerRequest));

      return false;
    }

    if (headerResponse->words > 0) {
      switch (headerResponse->typeID) {
        case enums::transactions::Read:
        case enums::transactions::NonIncrementingRead:
        case enums::transactions::ConfigurationRead: {
          if (headerResponse->words != headerRequest->words) {
            spdlog::error("Read transaction failed: expected {} words, received: {}", static_cast<uint32_t>(headerRequest->words), static_cast<uint32_t>(headerResponse->words));
            return false;
          } else {
            if (request.getDataOut(idx) != nullptr) {
              memcpy(request.getDataOut(idx), headerResponse + 1, headerResponse->words * wordSize);
            }
            idxResponse += headerResponse->words;
            idxRequest += 1;
          }
        } break;

        case enums::transactions::RMWbits: {
          if (headerResponse->words != 1) {
            spdlog::error("RMWbits transaction no {} failed", idx);
            return false;
          }
          if (request.getDataOut(idx) != nullptr) {
            memcpy(request.getDataOut(idx), response.getBuffer() + idxResponse, wordSize);
            idxResponse++;
            idxRequest += 3;
          }
        } break;
        case enums::transactions::RMWsum: {
          if (headerResponse->words != 1) {
            spdlog::error("RMWsum transaction no {} failed", idx);
            return false;
          }
          if (request.getDataOut(idx) != nullptr) {
            memcpy(request.getDataOut(idx), response.getBuffer() + idxResponse, wordSize);
            idxResponse++;
            idxRequest += 2;
          }
        } break;

        case enums::transactions::Write:
        case enums::transactions::NonIncrementingWrite:
        case enums::transactions::ConfigurationWrite:
          idxRequest += headerRequest->words + 1;
          break;

        default:
          spdlog::error("Unknown transaction type: response cannot be processed");
          return false;
      }
    }

    if (headerResponse->infoCode != 0) {
      std::string message = headerResponse->infoCodeString();
      spdlog::error("Transaction response error: {}", message);
      return false;
    }
  }

  return true;
}

void IPbusMaster::intializeMutex(pthread_mutex_t& mutex)
{
  pthread_mutex_init(&mutex, NULL);
}

void IPbusMaster::setTimeout(std::chrono::milliseconds timeout)
{
  m_timeout = timeout;
}

std::chrono::milliseconds IPbusMaster::getTimeout() const
{
  return m_timeout;
}

} // namespace ipbus
