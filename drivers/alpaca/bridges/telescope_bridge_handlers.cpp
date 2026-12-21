/*******************************************************************************
  Copyright(c) 2025 Jasem Mutlaq. All rights reserved.

  INDI Alpaca Telescope Bridge - Handlers Implementation

  This program is free software; you can redistribute it and/or modify it
  under the terms of the GNU General Public License as published by the Free
  Software Foundation; either version 2 of the License, or (at your option)
  any later version.

  This program is distributed in the hope that it will be useful, but WITHOUT
  ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
  more details.

  You should have received a copy of the GNU Library General Public License
  along with this library; see the file COPYING.LIB.  If not, write to
  the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
  Boston, MA 02110-1301, USA.

  The full GNU General Public License is included in this distribution in the
  file called LICENSE.
*******************************************************************************/

#include "telescope_bridge.h"
#include "indilogger.h"
#include "device_manager.h"
#include "indimacros.h"

#include <httplib.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

#ifdef _USE_SYSTEM_JSONLIB
#include <nlohmann/json.hpp>
#else
#include <indijson.hpp>
#endif

using json = nlohmann::json;

// Common Alpaca API methods
void TelescopeBridge::handleConnected(const httplib::Request &req, httplib::Response &res)
{
    bool isConnected = m_Device.isConnected();
    json response;

    // Handle PUT request to connect/disconnect
    if (req.method == "PUT")
    {
        try
        {
            // Parse form-urlencoded data from request body
            std::map<std::string, std::string> formData;
            DeviceManager::parseFormUrlEncodedBody(req.body, formData);

            // Check if Connected parameter exists
            if (formData.find("Connected") == formData.end())
            {
                sendResponseValue(res, isConnected, false, "Missing Connected parameter");
                return;
            }

            // Convert Connected value to bool
            bool connected = (formData["Connected"] == "True" || formData["Connected"] == "true" ||
                              formData["Connected"] == "1");

            if (connected && !isConnected)
            {
                // Connect the device
                auto connectSw = m_Device.getSwitch("CONNECTION");
                if (connectSw)
                {
                    INDI::PropertySwitch switchProperty(connectSw);
                    switchProperty.reset();
                    switchProperty[0].setState(ISS_ON);
                    // Request to send the switch to the device
                    requestNewSwitch(switchProperty);
                    sendResponseValue(res, true);
                }
                else
                {
                    sendResponseValue(res, false, "Failed to connect device");
                }
            }
            else if (!connected && isConnected)
            {
                // Disconnect the device
                auto connectSw = m_Device.getSwitch("CONNECTION");
                if (connectSw)
                {
                    INDI::PropertySwitch switchProperty(connectSw);
                    switchProperty.reset();
                    switchProperty[1].setState(ISS_ON);
                    // Request to send the switch to the device
                    requestNewSwitch(switchProperty);
                    sendResponseValue(res, false);
                }
                else
                {
                    sendResponseValue(res, true, "Failed to disconnect device");
                }
            }
            else
            {
                // No change needed
                sendResponseValue(res, isConnected);
            }
        }
        catch (const std::exception &e)
        {
            sendResponseValue(res, isConnected, false, std::string("Invalid request: ") + e.what());
        }
    }
    else
    {
        // GET request
        sendResponseValue(res, isConnected);
    }
}

void TelescopeBridge::handleName(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::string deviceName = m_Device.getDeviceName();
    sendResponseValue(res, deviceName);
}

void TelescopeBridge::handleDescription(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::string description = std::string("INDI Telescope: ") + m_Device.getDeviceName();
    sendResponseValue(res, description);
}

void TelescopeBridge::handleDriverInfo(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::string driverInfo = "INDI Alpaca Bridge";
    sendResponseValue(res, driverInfo);
}

void TelescopeBridge::handleDriverVersion(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::string version = "1.0";
    sendResponseValue(res, version);
}

void TelescopeBridge::handleInterfaceVersion(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    sendResponseValue(res, 1);
}

// Telescope-specific properties
void TelescopeBridge::handleAlignmentMode(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);

    // Check if the telescope has a mount type property
    auto mountTypeSw = m_Device.getSwitch("TELESCOPE_MOUNT_TYPE");
    if (mountTypeSw)
    {
        INDI::PropertySwitch switchProperty(mountTypeSw);

        // ASCOM AlignmentMode values:
        // 0 = Alt/Az alignment
        // 1 = Polar (equatorial) alignment
        // 2 = German polar alignment

        // Check which mount type is active
        sendResponseValue(res, switchProperty.findOnSwitchIndex());
    }
    else
    {
        // If no mount type property is available, check if the telescope has horizontal coordinates
        bool hasHorizontalCoord = m_Device.getProperty("HORIZONTAL_COORD").isValid();
        bool hasEquatorialCoord = m_Device.getProperty("EQUATORIAL_EOD_COORD").isValid();

        if (hasHorizontalCoord && !hasEquatorialCoord)
        {
            sendResponseValue(res, 0); // Alt/Az alignment
        }
        else
        {
            // Default to German equatorial alignment
            sendResponseValue(res, 2);
        }
    }
}

void TelescopeBridge::handleAltitude(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::lock_guard<std::mutex> lock(m_Mutex);
    // Some drivers give altitudes below the horizon from 270 to 360 degrees
    sendResponseValue(res, m_CurrentALT > 180 ? m_CurrentALT - 360 : m_CurrentALT);
}

void TelescopeBridge::handleAzimuth(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::lock_guard<std::mutex> lock(m_Mutex);
    sendResponseValue(res, m_CurrentAZ);
}

void TelescopeBridge::handleCanPark(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    sendResponseValue(res, m_Device.getProperty("TELESCOPE_PARK").isValid());
}

void TelescopeBridge::handleCanPulseGuide(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    bool canPulseGuide = m_Device.getProperty("TELESCOPE_TIMED_GUIDE_NS").isValid() &&
                         m_Device.getProperty("TELESCOPE_TIMED_GUIDE_WE").isValid();
    sendResponseValue(res, canPulseGuide);
}

void TelescopeBridge::handleCanSetTracking(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    sendResponseValue(res, m_Device.getProperty("TELESCOPE_TRACK_STATE").isValid());
}

void TelescopeBridge::handleCanSetRightAscensionRate(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    sendResponseValue(res, canSetRaDecRates());
}

void TelescopeBridge::handleCanSetDeclinationRate(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    sendResponseValue(res, canSetRaDecRates());
}

void TelescopeBridge::handleCanSlew(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    sendResponseValue(res, m_Device.getProperty("EQUATORIAL_EOD_COORD").isValid());
}

void TelescopeBridge::handleCanMoveAxis(const httplib::Request &req, httplib::Response &res)
{
    auto axisIt = req.params.find("Axis");
    int axis = -1;
    try
    {
        if (axisIt != req.params.end())
            axis = std::stoi(axisIt->second);
    }
    catch (const std::exception &)
    {
    }
    if (axis < 0 || axis > 2)
    {
        sendResponseError(res, ASCOM_INVALID_VALUE, "Invalid Axis value. Must be 0, 1 or 2");
        return;
    }
    // The primary and secondary axes move with custom tracking rates or, failing that, with the motion switches
    bool can = axis < 2 && (canMoveAxisAtRate() || (axis == 0 ? m_Device.getSwitch("TELESCOPE_MOTION_WE") :
                                                    m_Device.getSwitch("TELESCOPE_MOTION_NS")));
    sendResponseValue(res, can);
}

void TelescopeBridge::handleCanSlewAsync(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    sendResponseValue(res, m_Device.getProperty("EQUATORIAL_EOD_COORD").isValid());
}

void TelescopeBridge::handleCanSlewAltAzAsync(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    // SlewToAltAzAsync is not implemented
    sendResponseValue(res, false);
}

void TelescopeBridge::handleCanSync(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    sendResponseValue(res, m_Device.getProperty("ON_COORD_SET").isValid());
}

void TelescopeBridge::handleDeclination(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::lock_guard<std::mutex> lock(m_Mutex);
    sendResponseValue(res, m_CurrentDEC);
}

void TelescopeBridge::handleDeclinationRate(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    double raOffset, decOffset;
    raDecRateOffsets(raOffset, decOffset);
    sendResponseValue(res, decOffset);
}

void TelescopeBridge::handleRightAscension(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::lock_guard<std::mutex> lock(m_Mutex);
    sendResponseValue(res, m_CurrentRA);
}

void TelescopeBridge::handleRightAscensionRate(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    double raOffset, decOffset;
    raDecRateOffsets(raOffset, decOffset);
    sendResponseValue(res, raOffset);
}

void TelescopeBridge::handleSideOfPier(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::lock_guard<std::mutex> lock(m_Mutex);
    sendResponseValue(res, m_PierSide);
}

void TelescopeBridge::handleSlewing(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    // ASCOM: Slewing is also true while MoveAxis moves an axis
    bool moveAxisActive;
    {
        std::lock_guard<std::mutex> lock(m_MoveAxisMutex);
        moveAxisActive = m_MoveAxisActive;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    sendResponseValue(res, m_IsSlewing || moveAxisActive);
}

void TelescopeBridge::handleTracking(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    // While MoveAxis uses custom tracking, report the tracking state it will restore
    {
        std::lock_guard<std::mutex> lock(m_MoveAxisMutex);
        if (m_MoveAxisActive)
        {
            sendResponseValue(res, m_SavedTracking);
            return;
        }
    }
    // The switch as last requested, until the driver answers: a Tracking write, or MoveAxis restoring tracking,
    // shows at once, as ASCOM expects, and a driver that refuses it sets the switch back
    auto trackState = m_Device.getSwitch("TELESCOPE_TRACK_STATE");
    auto on = trackState ? trackState.findWidgetByName("TRACK_ON") : nullptr;
    if (on)
    {
        sendResponseValue(res, on->getState() == ISS_ON);
        return;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    sendResponseValue(res, m_IsTracking);
}

void TelescopeBridge::handleAtPark(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::lock_guard<std::mutex> lock(m_Mutex);
    sendResponseValue(res, m_IsParked);
}

// Telescope-specific actions
void TelescopeBridge::handleAbortSlew(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    if (isParked())
    {
        sendResponseError(res, ASCOM_PARKED, "The mount is parked");
        return;
    }
    // AbortSlew also stops MoveAxis. With custom tracking, stopping the axes restores the mount's tracking.
    {
        std::lock_guard<std::mutex> lock(m_MoveAxisMutex);
        if (m_MoveAxisActive)
        {
            stopMoveAxis();
            sendResponseStatus(res, true);
            return;
        }
    }
    bool success = false;
    auto abortSw = m_Device.getSwitch("TELESCOPE_ABORT_MOTION");
    if (abortSw)
    {
        INDI::PropertySwitch switchProperty(abortSw);
        switchProperty.reset();
        switchProperty[0].setState(ISS_ON);
        // Request to send the switch to the device
        requestNewSwitch(switchProperty);
        success = true;
    }

    sendResponseStatus(res, success, success ? "" : "Failed to abort slew");
}

void TelescopeBridge::handlePark(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    bool success = false;
    auto parkSw = m_Device.getSwitch("TELESCOPE_PARK");
    if (parkSw)
    {
        INDI::PropertySwitch switchProperty(parkSw);
        switchProperty.reset();
        switchProperty[0].setState(ISS_ON);
        // Request to send the switch to the device
        requestNewSwitch(switchProperty);
        success = true;
    }

    sendResponseStatus(res, success, success ? "" : "Failed to park telescope");
}

void TelescopeBridge::handleUnpark(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    bool success = false;
    auto parkSw = m_Device.getSwitch("TELESCOPE_PARK");
    if (parkSw)
    {
        INDI::PropertySwitch switchProperty(parkSw);
        switchProperty.reset();
        switchProperty[1].setState(ISS_ON);
        // Request to send the switch to the device
        requestNewSwitch(switchProperty);
        success = true;
    }

    sendResponseStatus(res, success, success ? "" : "Failed to unpark telescope");
}

void TelescopeBridge::handleSlewToCoordinates(const httplib::Request &req, httplib::Response &res)
{
    bool success = false;
    try
    {
        // Parse form-urlencoded data from request body
        std::map<std::string, std::string> formData;
        DeviceManager::parseFormUrlEncodedBody(req.body, formData);

        // Check if required parameters exist
        if (formData.find("RightAscension") == formData.end() || formData.find("Declination") == formData.end())
        {
            sendResponseStatus(res, false, "Missing RightAscension or Declination parameter");
            return;
        }

        // Convert values to double
        double ra = std::stod(formData["RightAscension"]);
        double dec = std::stod(formData["Declination"]);

        auto coordSet = m_Device.getSwitch("ON_COORD_SET");
        auto eqCoord = m_Device.getNumber("EQUATORIAL_EOD_COORD");
        if (coordSet && eqCoord)
        {
            // Set to TRACK mode
            INDI::PropertySwitch switchProperty(coordSet);
            switchProperty.reset();
            switchProperty[0].setState(ISS_ON);
            // Request to send the switch to the device
            requestNewSwitch(switchProperty);

            // Set coordinates
            INDI::PropertyNumber numberProperty(eqCoord);
            for (auto &num : numberProperty)
            {
                if (num.isNameMatch("RA"))
                    num.setValue(ra);
                else if (num.isNameMatch("DEC"))
                    num.setValue(dec);
            }
            // Request to send the coordinates to the device
            requestNewNumber(numberProperty);
            success = true;

            // Update target coordinates
            m_TargetRA = ra;
            m_TargetDEC = dec;
        }
    }
    catch (const std::exception &e)
    {
        DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_ERROR, "Failed to parse SlewToCoordinates request: %s", e.what());
    }

    sendResponseStatus(res, success, success ? "" : "Failed to slew to coordinates");
}

void TelescopeBridge::handleSlewToCoordinatesAsync(const httplib::Request &req, httplib::Response &res)
{
    // Same implementation as SlewToCoordinates for now
    handleSlewToCoordinates(req, res);
}

void TelescopeBridge::handleSyncToCoordinates(const httplib::Request &req, httplib::Response &res)
{
    bool success = false;
    try
    {
        // Parse form-urlencoded data from request body
        std::map<std::string, std::string> formData;
        DeviceManager::parseFormUrlEncodedBody(req.body, formData);

        // Check if required parameters exist
        if (formData.find("RightAscension") == formData.end() || formData.find("Declination") == formData.end())
        {
            sendResponseStatus(res, false, "Missing RightAscension or Declination parameter");
            return;
        }

        // Convert values to double
        double ra = std::stod(formData["RightAscension"]);
        double dec = std::stod(formData["Declination"]);

        auto coordSet = m_Device.getSwitch("ON_COORD_SET");
        auto eqCoord = m_Device.getNumber("EQUATORIAL_EOD_COORD");
        if (coordSet && eqCoord)
        {
            // Set to SYNC mode
            INDI::PropertySwitch switchProperty(coordSet);
            switchProperty.reset();
            switchProperty[1].setState(ISS_ON);
            // Request to send the switch to the device
            requestNewSwitch(switchProperty);

            // Set coordinates
            INDI::PropertyNumber numberProperty(eqCoord);
            for (auto &num : numberProperty)
            {
                if (num.isNameMatch("RA"))
                    num.setValue(ra);
                else if (num.isNameMatch("DEC"))
                    num.setValue(dec);
            }
            // Request to send the coordinates to the device
            requestNewNumber(numberProperty);
            success = true;
        }
    }
    catch (const std::exception &e)
    {
        DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_ERROR, "Failed to parse SyncToCoordinates request: %s", e.what());
    }

    sendResponseStatus(res, success, success ? "" : "Failed to sync to coordinates");
}

void TelescopeBridge::handlePulseGuide(const httplib::Request &req, httplib::Response &res)
{
    bool success = false;
    try
    {
        // Parse form-urlencoded data from request body
        std::map<std::string, std::string> formData;
        DeviceManager::parseFormUrlEncodedBody(req.body, formData);

        // Check if required parameters exist
        if (formData.find("Direction") == formData.end() || formData.find("Duration") == formData.end())
        {
            sendResponseStatus(res, false, "Missing Direction or Duration parameter");
            return;
        }

        // Convert values to integers
        int direction = std::stoi(formData["Direction"]);
        int duration = std::stoi(formData["Duration"]);

        // Direction: 0=North, 1=South, 2=East, 3=West
        if (direction == 0 || direction == 1)
        {
            auto guideNS = m_Device.getNumber("TELESCOPE_TIMED_GUIDE_NS");
            if (guideNS)
            {
                INDI::PropertyNumber numberProperty(guideNS);
                numberProperty[direction].setValue(duration);
                // Request to send the guide command to the device
                requestNewNumber(numberProperty);
                success = true;
            }
        }
        else if (direction == 2 || direction == 3)
        {
            auto guideWE = m_Device.getNumber("TELESCOPE_TIMED_GUIDE_WE");
            if (guideWE)
            {
                INDI::PropertyNumber numberProperty(guideWE);
                numberProperty[direction - 2].setValue(duration);
                // Request to send the guide command to the device
                requestNewNumber(numberProperty);
                success = true;
            }
        }
    }
    catch (const std::exception &e)
    {
        DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_ERROR, "Failed to parse PulseGuide request: %s", e.what());
    }

    sendResponseStatus(res, success, success ? "" : "Failed to pulse guide");
}

void TelescopeBridge::handleMoveAxis(const httplib::Request &req, httplib::Response &res)
{
    int axis;
    double rate;
    try
    {
        // Parse form-urlencoded data from request body
        std::map<std::string, std::string> formData;
        DeviceManager::parseFormUrlEncodedBody(req.body, formData);

        // Check if required parameters exist
        if (formData.find("Axis") == formData.end() || formData.find("Rate") == formData.end())
        {
            sendResponseError(res, ASCOM_INVALID_VALUE, "Missing Axis or Rate parameter");
            return;
        }

        // Convert values
        axis = std::stoi(formData["Axis"]);
        rate = std::stod(formData["Rate"]);
    }
    catch (const std::exception &e)
    {
        DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_ERROR, "Failed to parse MoveAxis request: %s", e.what());
        sendResponseError(res, ASCOM_INVALID_VALUE, "Invalid Axis or Rate parameter");
        return;
    }

    // CanMoveAxis is false for the tertiary axis
    if (axis == 2)
    {
        sendResponseError(res, ASCOM_NOT_IMPLEMENTED, "The tertiary axis can not be moved");
        return;
    }
    if (axis < 0 || axis > 1 || !std::isfinite(rate))
    {
        sendResponseError(res, ASCOM_INVALID_VALUE, "Invalid Axis or Rate value");
        return;
    }
    if (isParked())
    {
        sendResponseError(res, ASCOM_PARKED, "The mount is parked");
        return;
    }

    // Drivers with custom tracking rates move the axis at exactly the requested rate
    if (canMoveAxisAtRate())
    {
        double limit = maxMoveAxisRate(axis);
        if (std::fabs(rate) > limit)
        {
            sendResponseError(res, ASCOM_INVALID_VALUE, "Rate " + std::to_string(rate) +
                              " deg/s is outside the axis rates (at most " + std::to_string(limit) + " deg/s)");
            return;
        }
        bool success = moveAxisAtRate(axis, rate);
        sendResponseStatus(res, success, success ? "" : "Failed to move axis");
        return;
    }

    bool success = false;
    moveAxisWithMotion(axis, rate, success);
    sendResponseStatus(res, success, success ? "" : "Failed to move axis");
}

// Without custom tracking rates: the motion switches, at the slew rate preset nearest to the rate
void TelescopeBridge::moveAxisWithMotion(int axis, double rate, bool &success)
{
    try
    {
        // Get the slew rate property
        auto slewRateSP = m_Device.getSwitch("TELESCOPE_SLEW_RATE");

        // Try to set an appropriate slew rate based on the magnitude of the rate
        // Only if we can determine a good conversion
        if (slewRateSP)
        {
            INDI::PropertySwitch slewRateProperty(slewRateSP);
            int numRates = slewRateProperty.count();

            // Only attempt to set slew rate if we have a non-zero rate
            if (numRates > 0 && std::fabs(rate) > 0)
            {
                // The sidereal rate is approximately 0.004178 degrees/second
                const double SIDEREAL_RATE_DEG_SEC = 0.004178;

                // Calculate how many times the sidereal rate this is
                double rateMultiple = std::fabs(rate) / SIDEREAL_RATE_DEG_SEC;

                // Try to find the best matching slew rate
                int bestRateIndex = -1;
                double bestRateDiff = std::numeric_limits<double>::max();

                // First, try to extract rate multiples from the labels (e.g., "200x", "400x", etc.)
                std::vector<double> rateMultiples;
                rateMultiples.resize(numRates, 0);
                bool hasExplicitMultiples = false;

                for (int i = 0; i < numRates; i++)
                {
                    std::string label = slewRateProperty[i].getLabel();
                    // Look for patterns like "200x" or "400x" in the label
                    std::size_t xPos = label.find('x');
                    if (xPos != std::string::npos && xPos > 0)
                    {
                        // Try to extract the number before the 'x'
                        std::string numStr = label.substr(0, xPos);
                        // Remove any non-numeric characters
                        numStr.erase(std::remove_if(numStr.begin(), numStr.end(),
                                                    [](char c)
                        {
                            return !std::isdigit(c);
                        }),
                        numStr.end());

                        if (!numStr.empty())
                        {
                            try
                            {
                                double multiple = std::stod(numStr);
                                rateMultiples[i] = multiple;
                                hasExplicitMultiples = true;

                                // Calculate how close this rate is to our target
                                double diff = std::fabs(multiple - rateMultiple);
                                if (diff < bestRateDiff)
                                {
                                    bestRateDiff = diff;
                                    bestRateIndex = i;
                                }

                                DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_DEBUG,
                                             "Found slew rate multiple in label: %s = %.0fx",
                                             label.c_str(), multiple);
                            }
                            catch (const std::exception &e)
                            {
                                // Failed to convert to number, ignore this label
                            }
                        }
                    }
                }

                // If we couldn't extract multiples from labels, use our default mapping
                if (!hasExplicitMultiples)
                {
                    // Common slew rate multiples for different mounts
                    // Guide: ~1x, Centering: ~8x, Find: ~16x, Max: ~64x or higher
                    // These are approximate and vary by mount

                    // Select appropriate slew rate based on the multiple
                    if (rateMultiple <= 2)
                        bestRateIndex = 0; // Guide rate (slowest)
                    else if (rateMultiple <= 10)
                        bestRateIndex = std::min(1, numRates - 1); // Centering rate
                    else if (rateMultiple <= 30)
                        bestRateIndex = std::min(2, numRates - 1); // Find rate
                    else
                        bestRateIndex = numRates - 1; // Max rate (fastest)

                    DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_DEBUG,
                                 "Using default slew rate mapping for %.1fx sidereal", rateMultiple);
                }

                // Only set the slew rate if we determined a valid index
                if (bestRateIndex >= 0)
                {
                    slewRateProperty.reset();
                    slewRateProperty[bestRateIndex].setState(ISS_ON);
                    requestNewSwitch(slewRateProperty);

                    DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_DEBUG,
                                 "Setting slew rate to index %d (%s) for rate %.4f deg/sec (%.1fx sidereal)",
                                 bestRateIndex, slewRateProperty[bestRateIndex].getLabel(),
                                 std::fabs(rate), rateMultiple);
                }
            }
        }

        // Axis: 0=Primary (RA/AZ), 1=Secondary (DEC/ALT)
        if (axis == 0)
        {
            auto motionWE = m_Device.getSwitch("TELESCOPE_MOTION_WE");
            if (motionWE)
            {
                INDI::PropertySwitch switchProperty(motionWE);
                switchProperty.reset();
                if (rate > 0)
                    switchProperty[0].setState(ISS_ON); // West
                else if (rate < 0)
                    switchProperty[1].setState(ISS_ON); // East
                else
                {
                    // If rate is 0, stop motion
                    switchProperty[0].setState(ISS_OFF);
                    switchProperty[1].setState(ISS_OFF);
                }
                // Request to send the switch to the device
                requestNewSwitch(switchProperty);
                success = true;
            }
        }
        else if (axis == 1)
        {
            auto motionNS = m_Device.getSwitch("TELESCOPE_MOTION_NS");
            if (motionNS)
            {
                INDI::PropertySwitch switchProperty(motionNS);
                switchProperty.reset();
                if (rate > 0)
                    switchProperty[0].setState(ISS_ON); // North
                else if (rate < 0)
                    switchProperty[1].setState(ISS_ON); // South
                else
                {
                    // If rate is 0, stop motion
                    switchProperty[0].setState(ISS_OFF);
                    switchProperty[1].setState(ISS_OFF);
                }
                // Request to send the switch to the device
                requestNewSwitch(switchProperty);
                success = true;
            }
        }
    }
    catch (const std::exception &e)
    {
        DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_ERROR, "Failed to move axis: %s", e.what());
    }
}

void TelescopeBridge::handleAxisRates(const httplib::Request &req, httplib::Response &res)
{
    try
    {
        // Check if the Axis parameter exists in the query
        auto axisIt = req.params.find("Axis");
        if (axisIt == req.params.end())
        {
            sendResponseError(res, ASCOM_INVALID_VALUE, "Missing Axis parameter");
            return;
        }

        // Convert Axis value to int
        int axis = std::stoi(axisIt->second);

        // Validate axis value (0 = Primary/RA/AZ, 1 = Secondary/DEC/ALT, 2 = Tertiary)
        if (axis < 0 || axis > 2)
        {
            sendResponseError(res, ASCOM_INVALID_VALUE, "Invalid Axis value. Must be 0 (Primary/RA/AZ), 1 (Secondary/DEC/ALT) or 2 (Tertiary)");
            return;
        }

        // Create a JSON array of rate objects
        json ratesArray = json::array();

        // The tertiary axis can't move
        if (axis == 2)
        {
            sendResponseValue(res, ratesArray);
            return;
        }

        // With custom tracking rates, any rate up to the driver's track rate limit
        if (canMoveAxisAtRate())
        {
            ratesArray.push_back(
            {
                {"Minimum", 0.0},
                {"Maximum", maxMoveAxisRate(axis)}
            });
            sendResponseValue(res, ratesArray);
            return;
        }

        // 1x to 800x sidereal
        // hardcoded for now
        ratesArray.push_back(
        {
            {"Minimum", 0.00418}, // degrees/sec
            {"Maximum", 3.344}
        });

        // Send the response
        sendResponseValue(res, ratesArray);
    }
    catch (const std::exception &e)
    {
        DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_ERROR, "Failed to process AxisRates request: %s", e.what());
        sendResponseValue(res, json::array(), false, std::string("Error processing request: ") + e.what());
    }
}

void TelescopeBridge::handleSetTracking(const httplib::Request &req, httplib::Response &res)
{
    bool success = false;
    try
    {
        // Parse form-urlencoded data from request body
        std::map<std::string, std::string> formData;
        DeviceManager::parseFormUrlEncodedBody(req.body, formData);

        // Check if required parameters exist
        if (formData.find("Tracking") == formData.end())
        {
            sendResponseStatus(res, false, "Missing Tracking parameter");
            return;
        }

        // Convert Tracking value to bool
        bool tracking = (formData["Tracking"] == "True" || formData["Tracking"] == "true" ||
                         formData["Tracking"] == "1");

        auto trackState = m_Device.getSwitch("TELESCOPE_TRACK_STATE");
        if (trackState)
        {
            INDI::PropertySwitch switchProperty(trackState);
            switchProperty.reset();
            switchProperty[tracking ? 0 : 1].setState(ISS_ON);
            // Request to send the switch to the device
            requestNewSwitch(switchProperty);
            success = true;
        }
    }
    catch (const std::exception &e)
    {
        DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_ERROR, "Failed to parse SetTracking request: %s", e.what());
    }

    sendResponseStatus(res, success, success ? "" : "Failed to set tracking state");
}

void TelescopeBridge::handleSetRightAscensionRate(const httplib::Request &req, httplib::Response &res)
{
    setRaDecRateOffset(req, res, true);
}

void TelescopeBridge::handleSetDeclinationRate(const httplib::Request &req, httplib::Response &res)
{
    setRaDecRateOffset(req, res, false);
}

// Equatorial System
void TelescopeBridge::handleEquatorialSystem(const httplib::Request &req, httplib::Response &res)
{
    INDI_UNUSED(req);
    std::lock_guard<std::mutex> lock(m_Mutex);
    sendResponseValue(res, 1);
}

// Site Information
void TelescopeBridge::handleSiteLatitude(const httplib::Request &req, httplib::Response &res)
{
    auto geoCoord = m_Device.getNumber("GEOGRAPHIC_COORD");
    if (!geoCoord.isValid())
    {
        sendResponseValue(res, 0.0, false, "GEOGRAPHIC_COORD property not found");
        return;
    }

    // Handle PUT request to set site latitude
    if (req.method == "PUT")
    {
        try
        {
            // Parse form-urlencoded data from request body
            std::map<std::string, std::string> formData;
            DeviceManager::parseFormUrlEncodedBody(req.body, formData);

            // Check if SiteLatitude parameter exists
            if (formData.find("SiteLatitude") == formData.end())
            {
                sendResponseValue(res, 0.0, false, "Missing SiteLatitude parameter");
                return;
            }

            // Convert SiteLatitude value to double
            double latitude = std::stod(formData["SiteLatitude"]);

            // Update the GEOGRAPHIC_COORD property
            INDI::PropertyNumber numberProperty(geoCoord);
            for (auto &num : numberProperty)
            {
                if (num.isNameMatch("LAT"))
                    num.setValue(latitude);
            }

            // Request to send the updated property to the device
            requestNewNumber(numberProperty);
            sendResponseValue(res, latitude);
        }
        catch (const std::exception &e)
        {
            sendResponseValue(res, 0.0, false, std::string("Invalid request: ") + e.what());
        }
    }
    else
    {
        // GET request - return current latitude
        double latitude = 0.0;
        INDI::PropertyNumber numberProperty(geoCoord);
        for (auto &num : numberProperty)
        {
            if (num.isNameMatch("LAT"))
            {
                latitude = num.getValue();
                break;
            }
        }
        sendResponseValue(res, latitude);
    }
}

void TelescopeBridge::handleSiteLongitude(const httplib::Request &req, httplib::Response &res)
{
    auto geoCoord = m_Device.getNumber("GEOGRAPHIC_COORD");
    if (!geoCoord.isValid())
    {
        sendResponseValue(res, 0.0, false, "GEOGRAPHIC_COORD property not found");
        return;
    }

    // Handle PUT request to set site longitude
    if (req.method == "PUT")
    {
        try
        {
            // Parse form-urlencoded data from request body
            std::map<std::string, std::string> formData;
            DeviceManager::parseFormUrlEncodedBody(req.body, formData);

            // Check if SiteLongitude parameter exists
            if (formData.find("SiteLongitude") == formData.end())
            {
                sendResponseValue(res, 0.0, false, "Missing SiteLongitude parameter");
                return;
            }

            // Convert SiteLongitude value to double
            double longitude = std::stod(formData["SiteLongitude"]);

            // Update the GEOGRAPHIC_COORD property
            INDI::PropertyNumber numberProperty(geoCoord);
            for (auto &num : numberProperty)
            {
                if (num.isNameMatch("LONG"))
                    num.setValue(longitude);
            }

            // Request to send the updated property to the device
            requestNewNumber(numberProperty);
            sendResponseValue(res, longitude);
        }
        catch (const std::exception &e)
        {
            sendResponseValue(res, 0.0, false, std::string("Invalid request: ") + e.what());
        }
    }
    else
    {
        // GET request - return current longitude
        double longitude = 0.0;
        INDI::PropertyNumber numberProperty(geoCoord);
        for (auto &num : numberProperty)
        {
            if (num.isNameMatch("LONG"))
            {
                longitude = num.getValue();
                break;
            }
        }
        // INDI longitudes run 0 to 360 degrees east, ASCOM's -180 to +180 degrees east
        if (longitude > 180)
            longitude -= 360;
        sendResponseValue(res, longitude);
    }
}

void TelescopeBridge::handleSiteElevation(const httplib::Request &req, httplib::Response &res)
{
    auto geoCoord = m_Device.getNumber("GEOGRAPHIC_COORD");
    if (!geoCoord.isValid())
    {
        sendResponseValue(res, 0.0, false, "GEOGRAPHIC_COORD property not found");
        return;
    }

    // Handle PUT request to set site elevation
    if (req.method == "PUT")
    {
        try
        {
            // Parse form-urlencoded data from request body
            std::map<std::string, std::string> formData;
            DeviceManager::parseFormUrlEncodedBody(req.body, formData);

            // Check if SiteElevation parameter exists
            if (formData.find("SiteElevation") == formData.end())
            {
                sendResponseValue(res, 0.0, false, "Missing SiteElevation parameter");
                return;
            }

            // Convert SiteElevation value to double
            double elevation = std::stod(formData["SiteElevation"]);

            // Update the GEOGRAPHIC_COORD property
            INDI::PropertyNumber numberProperty(geoCoord);
            for (auto &num : numberProperty)
            {
                if (num.isNameMatch("ELEV"))
                    num.setValue(elevation);
            }

            // Request to send the updated property to the device
            requestNewNumber(numberProperty);
            sendResponseValue(res, elevation);
        }
        catch (const std::exception &e)
        {
            sendResponseValue(res, 0.0, false, std::string("Invalid request: ") + e.what());
        }
    }
    else
    {
        // GET request - return current elevation
        double elevation = 0.0;
        INDI::PropertyNumber numberProperty(geoCoord);
        for (auto &num : numberProperty)
        {
            if (num.isNameMatch("ELEV"))
            {
                elevation = num.getValue();
                break;
            }
        }
        sendResponseValue(res, elevation);
    }
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// MoveAxis through custom tracking
//
// Drivers that take signed custom tracking rates (TELESCOPE_TRACK_RATE in arcsec/s, used with TRACK_CUSTOM) can move
// each axis at any rate. MoveAxis then sets the primary axis' rate in TRACK_RATE_RA and the secondary axis' in
// TRACK_RATE_DE, with custom tracking on. On an equatorial mount these are the RA and Dec axes' rates (custom
// tracking at TRACKRATE_SIDEREAL on RA follows the stars, at 0 the axis stands still). Drivers that steer an Alt-Az
// mount's axes with these rates (e.g. Celestron GPS) take the azimuth rate in TRACK_RATE_RA and the altitude rate in
// TRACK_RATE_DE.
//
// As ASCOM specifies, tracking is suspended while an axis moves: the first MoveAxis saves the mount's tracking state,
// mode and custom rates, an axis moved back to 0 goes back to its tracking rate, and when both axes are at 0 the
// saved tracking is restored. A rate that reverses an axis is sent through 0, because INDI's telescope base class
// refuses to reverse a custom rate while tracking.
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////

bool TelescopeBridge::canMoveAxisAtRate() const
{
    auto trackRate = m_Device.getNumber("TELESCOPE_TRACK_RATE");
    auto trackMode = m_Device.getSwitch("TELESCOPE_TRACK_MODE");
    auto trackState = m_Device.getSwitch("TELESCOPE_TRACK_STATE");
    return trackRate && trackMode && trackState &&
           trackRate.findWidgetByName("TRACK_RATE_RA") && trackRate.findWidgetByName("TRACK_RATE_DE") &&
           trackMode.findWidgetByName("TRACK_CUSTOM") && trackState.findWidgetByName("TRACK_ON") &&
           trackState.findWidgetByName("TRACK_OFF");
}

// The largest rate an axis can move at in both directions, in deg/s: the driver's limits for the custom rate
double TelescopeBridge::maxMoveAxisRate(int axis) const
{
    auto trackRate = m_Device.getNumber("TELESCOPE_TRACK_RATE");
    auto rate = trackRate ? trackRate.findWidgetByName(axis == 0 ? "TRACK_RATE_RA" : "TRACK_RATE_DE") : nullptr;
    if (rate == nullptr || rate->getMax() <= rate->getMin())
        return 0;
    return std::min(std::fabs(rate->getMin()), std::fabs(rate->getMax())) / 3600.0;
}

// The rate of an axis that MoveAxis doesn't move, in arcsec/s: the rate it tracked at before
double TelescopeBridge::restingTrackRate(int axis) const
{
    if (!m_SavedTracking)
        return 0;
    if (m_SavedCustomMode)
        return m_SavedTrackRate[axis];
    // Tracking at a standard rate: an equatorial mount's RA axis turns at the sidereal rate. On an Alt-Az mount the
    // axes' tracking rates change with the position; the axis not moved stands still.
    return (axis == 0 && !isAltAzMount()) ? TRACKRATE_SIDEREAL : 0;
}

void TelescopeBridge::sendTrackRates(double ra, double de)
{
    auto trackRate = m_Device.getNumber("TELESCOPE_TRACK_RATE");
    trackRate.findWidgetByName("TRACK_RATE_RA")->setValue(ra);
    trackRate.findWidgetByName("TRACK_RATE_DE")->setValue(de);
    requestNewNumber(trackRate);
}

// Custom tracking at these rates (arcsec/s, RA then DE), with custom tracking mode, and tracking switched on if needed
// and trackingOn
void TelescopeBridge::sendCustomTrackRates(const double rates[2], bool trackingOn)
{
    auto trackRate = m_Device.getNumber("TELESCOPE_TRACK_RATE");
    auto trackMode = m_Device.getSwitch("TELESCOPE_TRACK_MODE");
    auto trackState = m_Device.getSwitch("TELESCOPE_TRACK_STATE");
    auto custom = trackMode.findWidgetByName("TRACK_CUSTOM");
    bool tracking = trackState.findWidgetByName("TRACK_ON")->getState() == ISS_ON;
    bool customMode = custom->getState() == ISS_ON;

    if (tracking && customMode)
    {
        // The base class refuses to reverse a rate while tracking: stop a reversing axis first. The driver handles
        // the two requests in order.
        double current[2] = {trackRate.findWidgetByName("TRACK_RATE_RA")->getValue(),
                             trackRate.findWidgetByName("TRACK_RATE_DE")->getValue()
                            };
        bool reverse[2] = {current[0] * rates[0] < 0, current[1] * rates[1] < 0};
        if (reverse[0] || reverse[1])
            sendTrackRates(reverse[0] ? 0 : rates[0], reverse[1] ? 0 : rates[1]);
        sendTrackRates(rates[0], rates[1]);
        return;
    }

    // Not tracking at custom rates yet: the base class keeps the rates for when it does
    sendTrackRates(rates[0], rates[1]);
    if (!customMode)
    {
        trackMode.reset();
        custom->setState(ISS_ON);
        requestNewSwitch(trackMode);
    }
    if (!tracking && trackingOn)
    {
        trackState.reset();
        trackState.findWidgetByName("TRACK_ON")->setState(ISS_ON);
        requestNewSwitch(trackState);
    }
}

bool TelescopeBridge::moveAxisAtRate(int axis, double rate)
{
    std::lock_guard<std::mutex> lock(m_MoveAxisMutex);

    if (!m_MoveAxisActive)
    {
        // Nothing to stop
        if (rate == 0)
            return true;

        // Save the tracking to restore when both axes are back to 0
        auto trackRate = m_Device.getNumber("TELESCOPE_TRACK_RATE");
        auto trackMode = m_Device.getSwitch("TELESCOPE_TRACK_MODE");
        auto trackState = m_Device.getSwitch("TELESCOPE_TRACK_STATE");
        m_SavedTracking = trackState.findWidgetByName("TRACK_ON")->getState() == ISS_ON;
        m_SavedTrackMode = trackMode.findOnSwitchIndex();
        m_SavedCustomMode = trackMode.findWidgetByName("TRACK_CUSTOM")->getState() == ISS_ON;
        m_SavedTrackRate[0] = trackRate.findWidgetByName("TRACK_RATE_RA")->getValue();
        m_SavedTrackRate[1] = trackRate.findWidgetByName("TRACK_RATE_DE")->getValue();
        m_MoveAxisRate[0] = m_MoveAxisRate[1] = 0;
        m_MoveAxisActive = true;
        DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_DEBUG,
                     "MoveAxis with custom tracking; saved tracking %s, mode %d, rates %f, %f arcsec/s",
                     m_SavedTracking ? "on" : "off", m_SavedTrackMode, m_SavedTrackRate[0], m_SavedTrackRate[1]);
    }

    m_MoveAxisRate[axis] = rate;
    if (m_MoveAxisRate[0] == 0 && m_MoveAxisRate[1] == 0)
    {
        stopMoveAxis();
        return true;
    }

    double rates[2];
    for (int i = 0; i < 2; i++)
        rates[i] = m_MoveAxisRate[i] != 0 ? m_MoveAxisRate[i] * 3600.0 : restingTrackRate(i);
    DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_DEBUG, "MoveAxis %d at %f deg/s: custom rates %f, %f arcsec/s",
                 axis, rate, rates[0], rates[1]);
    queueCustomTrackRates(rates);
    return true;
}

// Called with m_MoveAxisMutex held
void TelescopeBridge::queueCustomTrackRates(const double rates[2])
{
    m_PendingRates[0] = rates[0];
    m_PendingRates[1] = rates[1];
    m_RatePending = true;
    m_RateRequests++;
    if (!m_RateThread.joinable())
        m_RateThread = std::thread(&TelescopeBridge::rateSenderLoop, this);
    m_RateCV.notify_all();
}

void TelescopeBridge::rateSenderLoop()
{
    using namespace std::chrono;
    std::unique_lock<std::mutex> lock(m_MoveAxisMutex);
    while (!m_RateThreadStop)
    {
        if (!m_RatePending)
        {
            m_RateCV.wait_for(lock, milliseconds(100));
            continue;
        }

        // Let the other axis of the same step arrive, then let the driver answer the previous update
        auto mergeUntil = steady_clock::now() + milliseconds(RATE_MERGE_MS);
        while (!m_RateThreadStop && steady_clock::now() < mergeUntil)
            m_RateCV.wait_until(lock, mergeUntil);
        while (!m_RateThreadStop && m_RateInFlight &&
                steady_clock::now() - m_RateSentAt < milliseconds(RATE_ANSWER_TIMEOUT_MS))
            m_RateCV.wait_for(lock, milliseconds(5));

        // Send under the DeviceManager's lock, like the request handlers, and take it first to keep the lock order
        lock.unlock();
        std::unique_lock<std::mutex> managerLock;
        while (!m_RateThreadStop)
        {
            managerLock = DeviceManager::getInstance()->tryLock();
            if (managerLock.owns_lock())
                break;
            std::this_thread::sleep_for(milliseconds(1));
        }
        lock.lock();
        if (m_RateThreadStop || !m_RatePending || !m_MoveAxisActive)
            continue;
        m_RatePending = false;

        // Nothing to send if the mount already tracks at these rates (also the rates last asked for, until the
        // driver answers: a refusal puts the old ones back)
        auto trackRate = m_Device.getNumber("TELESCOPE_TRACK_RATE");
        auto trackMode = m_Device.getSwitch("TELESCOPE_TRACK_MODE");
        auto trackState = m_Device.getSwitch("TELESCOPE_TRACK_STATE");
        if (trackRate.findWidgetByName("TRACK_RATE_RA")->getValue() == m_PendingRates[0] &&
                trackRate.findWidgetByName("TRACK_RATE_DE")->getValue() == m_PendingRates[1] &&
                trackMode.findWidgetByName("TRACK_CUSTOM")->getState() == ISS_ON &&
                trackState.findWidgetByName("TRACK_ON")->getState() == ISS_ON)
            continue;

        if (m_RateInFlight)
            DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_WARNING,
                         "No answer to the last rate update in %d ms, sending the next one", RATE_ANSWER_TIMEOUT_MS);
        sendCustomTrackRates(m_PendingRates);
        m_RateInFlight = true;
        m_RateSentAt = steady_clock::now();
        m_RateUpdatesSent++;
        DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_DEBUG,
                     "Sent custom rates %f, %f arcsec/s (%lu MoveAxis, %lu rate updates so far)",
                     m_PendingRates[0], m_PendingRates[1], m_RateRequests, m_RateUpdatesSent);
    }
}

// Both axes back to 0: restore the tracking saved by the first MoveAxis. Called with m_MoveAxisMutex held.
void TelescopeBridge::stopMoveAxis()
{
    // Rates not yet sent must not follow the restore
    m_RatePending = false;
    m_MoveAxisActive = false;
    m_MoveAxisRate[0] = m_MoveAxisRate[1] = 0;

    auto trackMode = m_Device.getSwitch("TELESCOPE_TRACK_MODE");
    auto trackState = m_Device.getSwitch("TELESCOPE_TRACK_STATE");
    DEBUGFDEVICE(m_Device.getDeviceName(), INDI::Logger::DBG_DEBUG,
                 "MoveAxis stopped; restoring tracking %s, mode %d, rates %f, %f arcsec/s",
                 m_SavedTracking ? "on" : "off", m_SavedTrackMode, m_SavedTrackRate[0], m_SavedTrackRate[1]);

    if (m_SavedTracking && m_SavedCustomMode)
    {
        // Back to the custom rates it tracked at
        sendCustomTrackRates(m_SavedTrackRate);
        return;
    }

    if (!m_SavedTracking)
    {
        // Stop, then put back the rates and mode it had
        trackState.reset();
        trackState.findWidgetByName("TRACK_OFF")->setState(ISS_ON);
        requestNewSwitch(trackState);
    }
    // Switching the mode while tracking makes the mount track at that mode's rate. The custom rates are only kept.
    if (m_SavedTrackMode >= 0 && m_SavedTrackMode < static_cast<int>(trackMode.count()) &&
            trackMode.findOnSwitchIndex() != m_SavedTrackMode)
    {
        trackMode.reset();
        trackMode[m_SavedTrackMode].setState(ISS_ON);
        requestNewSwitch(trackMode);
    }
    sendTrackRates(m_SavedTrackRate[0], m_SavedTrackRate[1]);
}

bool TelescopeBridge::isParked() const
{
    auto park = m_Device.getSwitch("TELESCOPE_PARK");
    if (!park)
        return false;
    auto parked = park.findWidgetByName("PARK");
    return parked && parked->getState() == ISS_ON;
}

bool TelescopeBridge::isAltAzMount() const
{
    auto mountType = m_Device.getSwitch("TELESCOPE_MOUNT_TYPE");
    auto onType = mountType ? mountType.findOnSwitch() : nullptr;
    return onType != nullptr && onType->isNameMatch("ALTAZ");
}

// An Alt-Az mount's custom rates are its azimuth and altitude axes' rates, not RA and Dec rates
bool TelescopeBridge::canSetRaDecRates() const
{
    return canMoveAxisAtRate() && !isAltAzMount();
}

// ASCOM's RightAscensionRate is the offset from sidereal tracking in seconds of RA per sidereal second, and
// DeclinationRate in arcsec per second. With custom tracking, the RA axis turning at R arcsec/s (TRACKRATE_SIDEREAL
// follows the stars) moves the pointing in RA by (TRACKRATE_SIDEREAL - R) / TRACKRATE_SIDEREAL seconds of RA per
// sidereal second; the Dec axis's rate is the Dec offset. Otherwise both offsets are 0.
void TelescopeBridge::raDecRateOffsets(double &raOffset, double &decOffset) const
{
    raOffset = decOffset = 0;
    if (!canSetRaDecRates())
        return;
    bool custom;
    double rates[2];
    {
        std::lock_guard<std::mutex> lock(m_MoveAxisMutex);
        if (m_MoveAxisActive)
        {
            // The offsets that MoveAxis restores
            custom = m_SavedCustomMode;
            rates[0] = m_SavedTrackRate[0];
            rates[1] = m_SavedTrackRate[1];
        }
        else
        {
            auto trackRate = m_Device.getNumber("TELESCOPE_TRACK_RATE");
            custom = m_Device.getSwitch("TELESCOPE_TRACK_MODE").findWidgetByName("TRACK_CUSTOM")->getState() == ISS_ON;
            rates[0] = trackRate.findWidgetByName("TRACK_RATE_RA")->getValue();
            rates[1] = trackRate.findWidgetByName("TRACK_RATE_DE")->getValue();
        }
    }
    if (!custom)
        return;
    raOffset = (TRACKRATE_SIDEREAL - rates[0]) / TRACKRATE_SIDEREAL;
    decOffset = rates[1];
}

void TelescopeBridge::setRaDecRateOffset(const httplib::Request &req, httplib::Response &res, bool ra)
{
    const char *name = ra ? "RightAscensionRate" : "DeclinationRate";
    double offset;
    try
    {
        std::map<std::string, std::string> formData;
        DeviceManager::parseFormUrlEncodedBody(req.body, formData);
        if (formData.find(name) == formData.end())
        {
            sendResponseError(res, ASCOM_INVALID_VALUE, std::string("Missing ") + name + " parameter");
            return;
        }
        offset = std::stod(formData[name]);
    }
    catch (const std::exception &e)
    {
        sendResponseError(res, ASCOM_INVALID_VALUE, std::string("Invalid ") + name + " parameter");
        return;
    }

    if (!canSetRaDecRates())
    {
        sendResponseError(res, ASCOM_NOT_IMPLEMENTED, std::string(name) +
                          " needs an equatorial mount whose driver has custom tracking rates");
        return;
    }
    if (!std::isfinite(offset))
    {
        sendResponseError(res, ASCOM_INVALID_VALUE, std::string("Invalid ") + name + " value");
        return;
    }

    std::lock_guard<std::mutex> lock(m_MoveAxisMutex);
    if (m_MoveAxisActive)
    {
        sendResponseError(res, ASCOM_INVALID_OPERATION, "MoveAxis is moving the axes");
        return;
    }

    // The other axis keeps its offset
    auto trackRate = m_Device.getNumber("TELESCOPE_TRACK_RATE");
    bool custom = m_Device.getSwitch("TELESCOPE_TRACK_MODE").findWidgetByName("TRACK_CUSTOM")->getState() == ISS_ON;
    double rates[2] = {TRACKRATE_SIDEREAL, 0};
    if (custom)
    {
        rates[0] = trackRate.findWidgetByName("TRACK_RATE_RA")->getValue();
        rates[1] = trackRate.findWidgetByName("TRACK_RATE_DE")->getValue();
    }
    if (ra)
        rates[0] = TRACKRATE_SIDEREAL * (1 - offset);
    else
        rates[1] = offset;

    auto rate = trackRate.findWidgetByName(ra ? "TRACK_RATE_RA" : "TRACK_RATE_DE");
    int axis = ra ? 0 : 1;
    if (rates[axis] < rate->getMin() || rates[axis] > rate->getMax())
    {
        sendResponseError(res, ASCOM_INVALID_VALUE, std::string(name) + " " + std::to_string(offset) +
                          " is outside the driver's custom tracking rates");
        return;
    }

    // As custom tracking rates; tracking itself stays on or off, as ASCOM's offsets apply while tracking
    sendCustomTrackRates(rates, false);
    sendResponseStatus(res, true);
}
