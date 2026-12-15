#include"IPbusResponse.h"
#include <spdlog/spdlog.h>
namespace ipbus
{
    IPbusResponse::IPbusResponse()
    {
        m_buffer[0] = PacketHeader(enums::packets::Control, 0);
        m_transactionsNumber = 0;
        m_size = 1;
    }

    void IPbusResponse::reset(int packetID)
    {
        m_buffer[0] = PacketHeader(enums::packets::Control, packetID);
        m_transactionsNumber = 0;
        m_size = 1;
    }

    bool IPbusResponse::addTransaction(enums::transactions::TransactionType type, uint32_t* dataIn, uint8_t nWords, InfoCode infoCode)
    {
        if(m_size + nWords + 1 > maxPacket)
        {
            spdlog::warn("Response packet size exceeded");
        }

        m_buffer[m_size++] = TransactionHeader(type, nWords, m_transactionsNumber++, infoCode);
        if(infoCode != Response)
        {
            return true;
        }
        switch(type)
        {
            case enums::transactions::Read:
            case enums::transactions::NonIncrementingRead:
            case enums::transactions::ConfigurationRead:
            {
                memcpy(m_buffer + m_size, dataIn, nWords*wordSize);
                m_size += nWords;
            }
            break;

            case enums::transactions::Write:
            case enums::transactions::NonIncrementingWrite:
            case enums::transactions::ConfigurationWrite: 
            {
                if(dataIn != nullptr)
                {
                    spdlog::warn("Write transaction response should contain only header!");
                }
            }
            break;

            case enums::transactions::RMWbits:
            case enums::transactions::RMWsum:
            {
                if(nWords != 1)
                {
                    spdlog::warn("RMWbits/RMWsum response should contain only the register value before operation");
                }
                if(dataIn == nullptr)
                {
                    spdlog::error("RMWbits/RMWsum response data was not provided!");
                    return false;
                }
                memcpy(m_buffer + m_size, dataIn, wordSize);
                m_size++;
            }
            break;

            default:
                spdlog::warn("Unknown transaction type {}: no transaction was added", static_cast<int>(type));
                return false;
            break;
        }
        return true;
    }
}