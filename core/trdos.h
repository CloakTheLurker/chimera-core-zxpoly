/* core/trdos.h - the beta-disc: the TR-DOS ROM's WD1793 (K1818VG93) and the
 * disk in drive A.
 *
 * The reference's machine has BetaDiscInterface, a K1818VG93 and TrDosDisk
 * (components/betadisk). This is the same three things in one class:
 *
 *   - the ports, when the module has the TR-DOS ROM paged in
 *     (BetaDiscInterface.readIo/writeIo): 0x1F command/status, 0x3F track,
 *     0x5F sector, 0x7F data, 0xFF the system register;
 *   - the chip (K1818VG93): its registers, the status word, and the command
 *     state machine, which is stepped by the master's T-states the way the
 *     reference's is. The timings are the reference's: a turn of four frames,
 *     a sector 1/16 of that, the index mark 4 ms, and a track change paced by
 *     the command's two low bits;
 *   - the disk image (TrDosDisk): one TRD in drive A, served sector by sector.
 *
 * The sector's "CRC" is not in a TRD, so a sector that is in the image reads
 * clean; a sector that is not is the chip's "record not found".
 */
#pragma once

#include "zxpoly.h"

namespace zxpoly
{

class BetaDisc
{
public:
	// TrDosDisk's image: two sides of 86 tracks of 16 sectors of 256 bytes.
	static constexpr int kSectorSize = 256;
	static constexpr int kSectorsPerTrack = 16;
	static constexpr int kSides = 2;
	static constexpr int kTracks = 86;
	static constexpr int kMaxDiskBytes = kSides * kTracks * kSectorsPerTrack * kSectorSize;

	// K1818VG93's status bits.
	enum : u8
	{
		kStatusBusy = 0x01,
		kStatusDrq = 0x02,
		kStatusTr00 = 0x04,
		kStatusCrcError = 0x08,
		kStatusSeekError = 0x10,
		kStatusHeadLoaded = 0x20,
		kStatusWriteProtect = 0x40,
		kStatusNotReady = 0x80,
	};

	void Reset();

	/** Takes a TRD image (the bytes as the file holds them: track 0 holds the
	 * catalogue and the system sector, the data starts at track 1). Returns
	 * false when the image is not a whole number of sectors. */
	bool InsertDisk(const u8* data, int size);
	bool DiskPresent() const { return disk_size_ > 0; }
	int DiskSize() const { return disk_size_; }

	/** One scheduler iteration, with the master's T-states: K1818VG93.step -
	 * the disk's rotation and the index mark, then the command in flight. */
	void Advance(int tstates);

	/** The chip's ports, decoded on the low byte as BetaDiscInterface does.
	 * A read nobody answers returns -1. */
	int ReadIo(u16 port);
	void WriteIo(u16 port, u8 value);

	// For the tests and the state dump.
	u8 Status() const { return status_; }
	u8 TrackRegister() const { return track_reg_; }
	u8 SectorRegister() const { return sector_reg_; }
	u8 DataRegister() const { return data_reg_; }
	u8 DataWrittenRegister() const { return data_wr_reg_; }
	int Side() const { return side_; }
	bool MotorOn() const { return motor_; }
	bool Busy() const { return (status_ & kStatusBusy) != 0; }

private:
	void StepCommand(bool first);
	void StepRestore(u8 command, bool first);
	void StepSeek(u8 command, bool first);
	void StepStep(u8 command, int delta, bool first);
	void StepReadSector(u8 command, bool first);
	void StepWriteSector(u8 command, bool first);
	void StepReadAddress(u8 command, bool first);
	void StepReadTrack(u8 command, bool first);
	void StepWriteTrack(u8 command, bool first);
	void UpdateStatusTypeI();
	void LoadSector(int track, int sector);
	void ProvideReadData(u8 value);
	void ResetStatus(bool keep_lost_data);
	u8 ReadSectorByte() const;
	int OffsetOf(int track, int side, int sector) const;
	u8* SectorAt(int track, int side, int sector);
	const u8* SectorAt(int track, int side, int sector) const;

	// K1818VG93's timings, from the Pentagon profile: a turn of four frames,
	// a sector a sixteenth of it, the index mark 4 ms, and the four track-change
	// paces the seek command's two low bits choose between.
	static constexpr long long kDiskTurn = 4 * kFrameTStates;
	static constexpr long long kPerSector = kDiskTurn / kSectorsPerTrack;
	static constexpr long long kPerSectorBe = kFrameTStates / 640;
	static constexpr long long kIndexLength = (kFrameTStates * 80) / 1000;
	static constexpr long long kPerTrackChange[4] = {
		kFrameTStates / 4,
		kFrameTStates / 2,
		kFrameTStates,
		kFrameTStates + kFrameTStates / 3,
	};

	bool present_ = false;
	u8 disk_[kMaxDiskBytes] = {};
	int disk_size_ = 0;

	u8 status_ = 0;
	u8 command_ = 0;
	u8 track_reg_ = 0;
	u8 sector_reg_ = 0;
	u8 data_reg_ = 0;      // the data register the program reads
	u8 data_wr_reg_ = 0;   // the one it writes (the seek's target track)
	int side_ = 0;
	int drive_ = 0;
	bool motor_ = false;
	bool reset_in_ = false;

	// The command in flight.
	bool first_step_ = false;
	bool wait_data_rd_ = false;
	bool wait_data_wr_ = false;
	int counter_ = 0;
	int extra_counter_ = 0;
	int sector_offset_ = -1;   // the sector the command found, -1 when none
	int sector_count_ = 0;     // how many bytes it has

	// The spindle and the command's pacing.
	long long tstates_ = 0;
	long long index_change_ = -1;
	bool index_active_ = false;
	long long sector_positioning_ = 0;
	long long timeout_ = 0;
};

} // namespace zxpoly
