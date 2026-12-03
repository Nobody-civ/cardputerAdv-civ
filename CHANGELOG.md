# Civ: Zero - Changelog

## v2.1.2 - WiFi NTP & UI Fixes

### Bug Fixes
- Fixed cluttered "While You Were Away" popup - simplified to show only key info (era, population, tech, resources, events)
- Fixed NTP time sync to use WiFi instead of HTTP for better reliability on M5 devices
- Fixed WiFi setup UI - Ssid/Password settings now use proper text input instead of rename prompt
- Fixed away summary not showing due to incorrect time comparison logic

### Technical Notes
- NTP sync uses raw UDP socket (port 123) to avoid HTTP overhead
- Time drift calculation uses lastRtc value from save file for accuracy

## v2.0.0 - Civilization Renaissance

### New Era: The Modern World
- **Modern Age (1800)**: Industrialization, mass media, and global trade
- **Space Age (1950)**: Satellites, space travel, nuclear power
- **Information Age (1990)**: Computers, internet, digital communication
- **Transhuman Age (2050)**: AI, genetic engineering, nanotechnology
- **Singularity Age (2100)**: Post-biological evolution, uploaded minds

### New Techs (25+)
- **Modern**: Steam Power, Electricity, Radio, Television, Mass Production
- **Space**: Satellites, Nuclear Power, Space Travel, Moon Landing
- **Information**: Computers, Internet, GPS, Smartphones, Cloud Computing
- **Transhuman**: AI, Genetic Engineering, Nanotech, Brain-Computer Interface
- **Singularity**: Quantum Computing, Fusion Power, Colony Worlds, Transmigration, Immortality

### New Wonders
- Industrial Revolution
- Nuclear Age
- Space Age
- Internet Revolution

### New Sky Events
- Artificial Satellites
- Rocket Launch
- Aurora (nuclear)
- Red Dawn (Warmind)

### New Milestones
- First Industrial Nation
- Space Race Winner
- Networked Society
- Post-Scarcity

### New Social Policies
- Industrialization
- Scientific Progress
- Social Welfare
- Globalization

### New Buildings
- Factory
- Power Plant
- Research Lab
- University
- Hospital
- Stock Exchange
- TV Station
- Airport
- Spaceport

### New Units
- Factory Worker
- Soldier
- Tank
- Airplane
- Rocket
- Satellite
- Computer
- Smartphone

### New Events
- Industrial Revolution
- World War
- Moon Landing
- Internet Age
- AI Awakening
- Singularity

### Omega Convergence
- Final end-game: all civs upload to a shared digital realm
- Triggers when all civs reach Singularity Age
- The story continues beyond physical existence

### Developer Gifts
- Special bonuses for players who support the development
- Research boosts and unique items
- Enabled via the Radio tab in Settings

### Stability & Bug Fixes
- Improved filesystem handling (LittleFS fallback)
- Better error recovery
- Fixed various crash conditions

## v1.0.x - Original Release
- Stone Age to Middle Ages civilization simulation
- Multiplayer via LoRa radio
- Trade, diplomacy, war, research
- 4 eras: Stone, Bronze, Iron, Middle Ages