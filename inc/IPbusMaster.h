#ifndef IPbusInterface_H
#define IPbusInterface_H

#include <mutex>
#include <asio.hpp>
#include <memory>
#include<chrono>
#include <pthread.h>

#include "IPbusPacket.h"
#include "IPbusRequest.h"
#include "IPbusResponse.h"
#include "IPbusStatusPacket.h"

/* Should be used instead of simple "return" in every method that locks m_link_mutex */
#define RETURN_AND_RELEASE(mutex, statement) \
  pthread_mutex_unlock(&mutex);              \
  return statement;

namespace ipbus
{

class IPbusMaster
{
 private:
  // ASIO //

  asio::io_context& m_ioContext;

  uint16_t m_localPort;
  uint16_t m_remotePort;

  std::string m_ipAddress;

  asio::ip::udp::endpoint m_localEndpoint;
  asio::ip::udp::endpoint m_remoteEndpoint;

  asio::ip::udp::socket m_socket;

  // IPBUS status //

  const StatusPacket m_status;
  StatusPacket m_statusRespone;
  bool m_isAvailable{ false };

  bool openSocket();

  // Sync communication

  size_t receive(char* destBuffer, size_t maxSize);

  void handleReceive(const asio::error_code& ec, std::size_t length);
  void handleDeadline();
  asio::steady_timer m_timer;

  enum class ReceiveStatus{Wait, Expired, Received} m_receiveStatus;
  pthread_mutex_t m_receiveStatusMutex;

  size_t m_receivedSize;
  asio::error_code m_error;

  std::chrono::milliseconds m_timeout{2000};

  pthread_mutex_t m_linkMutex;
  void intializeMutex(pthread_mutex_t& mutex);

  bool processResponse(IPbusRequest& request, IPbusResponse& response);

 public:

  IPbusMaster(asio::io_context& ioContext, std::string address = "172.20.75.175", uint16_t lport = 0, uint16_t rport = 50001);
  virtual ~IPbusMaster() {}

  bool checkStatus();
  bool reopen();

  bool transceive(IPbusRequest& request, IPbusResponse& response);

  bool isIPbusOK() { return m_isAvailable; }

  void setTimeout(std::chrono::milliseconds timeout);
  std::chrono::milliseconds getTimeout() const;
};

} // namespace ipbus

#endif