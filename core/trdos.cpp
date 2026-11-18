/* core/trdos.cpp - see trdos.h. Every block below names the reference method it
 * comes from; the timings and the status bits are K1818VG93's. */

#include "trdos.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace zxpoly
{

namespace
{

bool TraceOn()
{
	static const bool on = getenv("ZXPOLY_DISK_TRACE") != nullptr;
	return on;
}

} // namespace

void BetaDisc::Reset()
{
	// K1818VG93.reset: the registers and the command state; the disk stays in
	// the drive, as a disk stays in a real one.
	status_ = 0;
	command_ = 0;
	track_reg_ = 0;
	sector_reg_ = 0;
	data_reg_ = 0;
	data_wr_reg_ = 0;
	side_ = 0;
	drive_ = 0;
	motor_ = false;
	first_step_ = false;
	wait_data_rd_ = false;
	wait_data_wr_ = false;
	counter_ = 0;
	extra_counter_ = 0;
	sector_offset_ = -1;
	sector_count_ = 0;
	tstates_ = 0;
	index_change_ = -1;
	index_active_ = false;
	sector_positioning_ = 0;
	timeout_ = 0;
}

bool BetaDisc::InsertDisk(const u8* data, int size)
{
	if(data == nullptr || size <= 0 || size > kMaxDiskBytes) return false;
	if(size % kSectorSize != 0) return false;
	std::memset(disk_, 0, sizeof disk_);
	std::memcpy(disk_, data, static_cast<size_t>(size));
	disk_size_ = size;
	sector_offset_ = -1;
	return true;
}

int BetaDisc::OffsetOf(int track, int side, int sector) const
{
	// The TRD order: track 0 side 0, track 0 side 1, track 1 side 0 ... with the
	// sector number 1-based.
	if(track < 0 || track >= kTracks || side < 0 || side >= kSides) return -1;
	if(sector < 1 || sector > kSectorsPerTrack) return -1;
	const int offset = ((track * kSides + side) * kSectorsPerTrack + (sector - 1)) * kSectorSize;
	if(offset < 0 || offset + kSectorSize > disk_size_) return -1;
	return offset;
}

u8* BetaDisc::SectorAt(int track, int side, int sector)
{
	const int offset = OffsetOf(track, side, sector);
	return offset < 0 ? nullptr : disk_ + offset;
}

const u8* BetaDisc::SectorAt(int track, int side, int sector) const
{
	const int offset = OffsetOf(track, side, sector);
	return offset < 0 ? nullptr : disk_ + offset;
}

void BetaDisc::ResetStatus(bool keep_lost_data)
{
	status_ = keep_lost_data ? static_cast<u8>(status_ & kStatusTr00) : 0;
}

void BetaDisc::UpdateStatusTypeI()
{
	// K1818VG93.updateStatusForCommandsTypeI: TR00 at track 0, and bit 1 is the
	// index mark (set when there is no disk at all).
	if(track_reg_ == 0) status_ = static_cast<u8>(status_ | kStatusTr00);
	else status_ = static_cast<u8>(status_ & ~kStatusTr00);

	if(disk_size_ <= 0) status_ = static_cast<u8>(status_ | kStatusDrq);
	else if(index_active_) status_ = static_cast<u8>(status_ | kStatusDrq);
	else status_ = static_cast<u8>(status_ & ~kStatusDrq);
}

void BetaDisc::LoadSector(int track, int sector)
{
	// K1818VG93.loadSector: the sector the command works on, or none.
	sector_offset_ = OffsetOf(track, side_, sector);
	sector_count_ = sector_offset_ < 0 ? 0 : kSectorSize;
}

void BetaDisc::ProvideReadData(u8 value)
{
	data_reg_ = value;
	wait_data_rd_ = true;
}

u8 BetaDisc::ReadSectorByte() const
{
	return disk_[sector_offset_ + counter_ - 1];
}

void BetaDisc::Advance(int tstates)
{
	// K1818VG93.step: the spindle, the type-I status, then the command in flight.
	tstates_ += tstates;
	if(disk_size_ <= 0)
	{
		status_ = static_cast<u8>(status_ | kStatusNotReady);
	}
	else
	{
		status_ = static_cast<u8>(status_ & ~kStatusNotReady);
		if(tstates_ >= index_change_)
		{
			index_change_ = tstates_ + (index_active_ ? kDiskTurn - kIndexLength : kIndexLength);
			index_active_ = !index_active_;
		}
		if((command_ & 0x80) == 0) UpdateStatusTypeI();
	}

	if((status_ & kStatusBusy) != 0)
	{
		const bool first = first_step_;
		first_step_ = false;
		StepCommand(first);
	}
}

int BetaDisc::ReadIo(u16 port)
{
	switch(port & 0xFF)
	{
	case 0x1F: return status_;
	case 0x3F: return track_reg_;
	case 0x5F: return sector_reg_;
	case 0x7F:
	{
		// K1818VG93.read(ADDR_DATA): taking the byte clears the data request.
		if(wait_data_rd_)
		{
			wait_data_rd_ = false;
			status_ = static_cast<u8>(status_ & ~kStatusDrq);
		}
		return data_reg_;
	}
	case 0xFF:
	{
		// BetaDiscInterface.readIo's 0xFF: DRQ at bit 6, ready at bit 7.
		u8 result = 0;
		if((status_ & kStatusDrq) != 0) result = static_cast<u8>(result | 0x40);
		if((status_ & kStatusBusy) == 0) result = static_cast<u8>(result | 0x80);
		return result;
	}
	default:
		break;
	}
	return -1;
}

void BetaDisc::WriteIo(u16 port, u8 value)
{
	switch(port & 0xFF)
	{
	case 0x1F:
	{
		// K1818VG93.write(ADDR_COMMAND_STATE): a command only starts when the
		// chip is idle, except a force-interrupt, which lands in a busy chip.
		if((status_ & kStatusBusy) != 0)
		{
			if((value >> 4) == 0xD)
			{
				command_ = value;
				first_step_ = true;
				wait_data_rd_ = false;
				wait_data_wr_ = false;
				timeout_ = 0;
				status_ = static_cast<u8>(status_ | kStatusBusy);
			}
			break;
		}
		switch(value >> 4)
		{
		case 0x8:
		case 0x9:
		case 0xA:
		case 0xB:
		case 0xC:
		case 0xE:
		case 0xF:
			ResetStatus(false);
			break;
		default:
			break;
		}
		timeout_ = 0;
		command_ = value;
		first_step_ = true;
		wait_data_rd_ = false;
		wait_data_wr_ = false;
		status_ = static_cast<u8>(status_ | kStatusBusy);
		if(TraceOn())
		{
			std::fprintf(stderr, "DISK command %02X at track %u sector %u side %d\n",
				value, track_reg_, sector_reg_, side_);
		}
		break;
	}
	case 0x3F:
		if((status_ & kStatusBusy) == 0) track_reg_ = value;
		break;
	case 0x5F:
		if((status_ & kStatusBusy) == 0) sector_reg_ = value;
		break;
	case 0x7F:
		if(wait_data_wr_)
		{
			wait_data_wr_ = false;
			status_ = static_cast<u8>(status_ & ~kStatusDrq);
		}
		data_wr_reg_ = value;
		break;
	case 0xFF:
	{
		// BetaDiscInterface.setSystemReg: drive in bits 0-1, reset in bit 2,
		// motor in bit 3, side in bit 4, density in bit 6.
		drive_ = value & 3;
		motor_ = (value & 0x08) != 0;
		if((value & 0x04) != 0 && !reset_in_) Reset();
		reset_in_ = (value & 0x04) != 0;
		// The reference's head index is the inverted side bit (TrDosDisk
		// .setHeadIndex((ffPort >> 4) ^ 1)), where head 0 is the side that
		// holds track 0's catalogue.
		side_ = ((value >> 4) & 1) ^ 1;
		break;
	}
	default:
		break;
	}
}

void BetaDisc::StepCommand(bool first)
{
	switch(command_ >> 4)
	{
	case 0x0: StepRestore(command_, first); break;
	case 0x1: StepSeek(command_, first); break;
	case 0x2: StepStep(command_, 1, first); break;
	case 0x3: StepStep(command_, 1, first); break;
	case 0x4: StepStep(command_, 1, first); break;
	case 0x5: StepStep(command_, 1, first); break;
	case 0x6: StepStep(command_, -1, first); break;
	case 0x7: StepStep(command_, -1, first); break;
	case 0x8: StepReadSector(command_, first); break;
	case 0x9: StepReadSector(command_, first); break;
	case 0xA: StepWriteSector(command_, first); break;
	case 0xB: StepWriteSector(command_, first); break;
	case 0xC: StepReadAddress(command_, first); break;
	case 0xD:
		// Force interrupt: the command in flight stops.
		timeout_ = -1;
		status_ = static_cast<u8>(status_ & ~kStatusBusy);
		break;
	case 0xE: StepReadTrack(command_, first); break;
	case 0xF: StepWriteTrack(command_, first); break;
	}
}

void BetaDisc::StepRestore(u8 command, bool first)
{
	// K1818VG93.cmdRestore: the head walks to track 0 one track a step.
	ResetStatus(false);
	if(first) counter_ = 0;
	if(disk_size_ <= 0)
	{
		status_ = static_cast<u8>(status_ | kStatusNotReady);
		return;
	}
	if((command & 0x08) != 0) status_ = static_cast<u8>(status_ | kStatusHeadLoaded);
	if(counter_ < 0xFF && track_reg_ > 0)
	{
		--track_reg_;
		LoadSector(track_reg_, 1);
		if(sector_offset_ < 0)
		{
			status_ = static_cast<u8>(status_ | kStatusSeekError);
		}
		else
		{
			sector_reg_ = 1;
			status_ = static_cast<u8>(status_ | kStatusBusy);
		}
	}
	else if(track_reg_ != 0)
	{
		LoadSector(track_reg_, 1);
		if(sector_offset_ >= 0) sector_reg_ = 1;
		status_ = static_cast<u8>(status_ | kStatusSeekError);
	}
}

void BetaDisc::StepSeek(u8 command, bool first)
{
	// K1818VG93.cmdSeek: the head steps toward the data register's track, paced
	// by the command's bit 1 (tstatesPerTrackChange[command & 2]).
	ResetStatus(false);
	if((command & 0x08) != 0) status_ = static_cast<u8>(status_ | kStatusHeadLoaded);
	if(disk_size_ <= 0)
	{
		status_ = static_cast<u8>(status_ | kStatusNotReady);
		return;
	}
	if(first) timeout_ = tstates_ + kPerSectorBe;

	bool completed = false;
	if(tstates_ >= timeout_)
	{
		if(track_reg_ != data_wr_reg_)
		{
			if(track_reg_ < data_wr_reg_) ++track_reg_;
			else --track_reg_;
			sector_reg_ = 1;
			LoadSector(track_reg_, sector_reg_);
			timeout_ = tstates_ + kPerTrackChange[command & 2];
		}
		completed = track_reg_ == data_wr_reg_;
		if(sector_offset_ < 0)
		{
			status_ = static_cast<u8>(status_ | kStatusSeekError);
			completed = true;
		}
	}
	if(!completed) status_ = static_cast<u8>(status_ | kStatusBusy);
}

void BetaDisc::StepStep(u8 command, int delta, bool first)
{
	// K1818VG93.cmdStep/cmdStepIn/cmdStepOut: one track a step at the pace the
	// command's bit 1 chooses.
	ResetStatus(false);
	if((command & 0x08) != 0) status_ = static_cast<u8>(status_ | kStatusHeadLoaded);
	if(disk_size_ <= 0)
	{
		status_ = static_cast<u8>(status_ | kStatusNotReady);
		return;
	}
	if(first) timeout_ = tstates_ + kPerSectorBe;
	if(tstates_ < timeout_)
	{
		status_ = static_cast<u8>(status_ | kStatusBusy);
		return;
	}
	const int target = static_cast<int>(track_reg_) + delta;
	track_reg_ = static_cast<u8>(target < 0 ? 0 : target);
	sector_reg_ = 1;
	LoadSector(track_reg_, sector_reg_);
	timeout_ = tstates_ + kPerTrackChange[command & 2];
}

void BetaDisc::StepReadSector(u8 command, bool first)
{
	// K1818VG93.cmdReadSector: the sector is found, positioned, then handed over
	// a byte at a time, a step each, with the chip's own two-byte timeout.
	ResetStatus(true);
	if(disk_size_ <= 0)
	{
		status_ = static_cast<u8>(status_ | kStatusNotReady);
		return;
	}

	LoadSector(track_reg_, sector_reg_);
	if(sector_offset_ >= 0 && (command & 0x02) != 0)
	{
		const int soft_side = (command >> 3) & 1;
		if(side_ != soft_side) sector_offset_ = -1;
	}
	if(sector_offset_ < 0)
	{
		wait_data_rd_ = false;
		data_reg_ = 0;
		status_ = static_cast<u8>(status_ | kStatusSeekError);
		return;
	}

	if(first)
	{
		counter_ = 0;
		sector_positioning_ = tstates_ + kPerSectorBe;
	}
	if(tstates_ < sector_positioning_)
	{
		status_ = static_cast<u8>(status_ | kStatusBusy);
		status_ = static_cast<u8>(status_ & ~kStatusDrq);
		return;
	}
	if(sector_positioning_ >= 0)
	{
		timeout_ = tstates_ + kPerSectorBe;
		sector_positioning_ = -1;
	}
	if(wait_data_rd_)
	{
		// The program has not taken the byte yet.
		if(tstates_ > timeout_) status_ = static_cast<u8>(status_ | kStatusTr00);
		else status_ = static_cast<u8>(status_ | kStatusDrq | kStatusBusy);
		return;
	}
	if(counter_ >= sector_count_)
	{
		// The sector is done; a multiple-record read steps to the next one.
		if((command & 0x10) != 0 && sector_reg_ < kSectorsPerTrack)
		{
			++sector_reg_;
			LoadSector(track_reg_, sector_reg_);
			if(sector_offset_ >= 0)
			{
				counter_ = 0;
				status_ = static_cast<u8>(status_ | kStatusBusy);
			}
		}
		return;
	}
	++counter_;
	const u8 value = ReadSectorByte();
	timeout_ = tstates_ + kPerSectorBe;
	ProvideReadData(value);
	status_ = static_cast<u8>(status_ | kStatusDrq | kStatusBusy);
}

void BetaDisc::StepWriteSector(u8 command, bool first)
{
	// K1818VG93.cmdWriteSector: the program's bytes go back to the image.
	ResetStatus(true);
	if(disk_size_ <= 0)
	{
		status_ = static_cast<u8>(status_ | kStatusNotReady);
		return;
	}
	LoadSector(track_reg_, sector_reg_);
	if(sector_offset_ >= 0 && (command & 0x01) != 0)
	{
		const int soft_side = (command >> 3) & 1;
		if(side_ != soft_side) sector_offset_ = -1;
	}
	if(sector_offset_ < 0)
	{
		wait_data_wr_ = false;
		data_reg_ = 0;
		status_ = static_cast<u8>(status_ | kStatusSeekError);
		return;
	}
	if(first)
	{
		counter_ = 0;
		wait_data_wr_ = true;
		sector_positioning_ = tstates_ + kPerSector;
	}
	if(tstates_ < sector_positioning_)
	{
		status_ = static_cast<u8>(status_ | kStatusBusy);
		return;
	}
	if(sector_positioning_ >= 0)
	{
		timeout_ = tstates_ + kPerSectorBe;
		sector_positioning_ = -1;
	}
	if(!wait_data_wr_)
	{
		wait_data_wr_ = true;
		if(counter_ >= sector_count_)
		{
			++sector_reg_;
			timeout_ = tstates_ + kPerSectorBe;
			if((command & 0x10) != 0 && sector_reg_ <= kSectorsPerTrack)
			{
				counter_ = 0;
				status_ = static_cast<u8>(status_ | kStatusBusy);
			}
		}
		else if(tstates_ > timeout_)
		{
			wait_data_wr_ = false;
			status_ = static_cast<u8>(status_ | kStatusSeekError);
		}
		else
		{
			timeout_ = tstates_ + kPerSectorBe;
			disk_[sector_offset_ + counter_] = data_wr_reg_;
			++counter_;
			status_ = static_cast<u8>(status_ | kStatusDrq | kStatusBusy);
		}
	}
	else
	{
		if(tstates_ > timeout_) status_ = static_cast<u8>(status_ | kStatusTr00);
		status_ = static_cast<u8>(status_ | kStatusDrq | kStatusBusy);
	}
}

void BetaDisc::StepReadAddress(u8 command, bool first)
{
	// K1818VG93.cmdReadAddress: the six bytes of the address mark, a step each.
	(void)command;
	ResetStatus(true);
	if(disk_size_ <= 0)
	{
		status_ = static_cast<u8>(status_ | kStatusNotReady);
		return;
	}
	if(first)
	{
		LoadSector(track_reg_, sector_reg_);
		if(sector_offset_ < 0) LoadSector(track_reg_, 1);
		counter_ = 6;
		extra_counter_ = 0;
		sector_positioning_ = tstates_ + kPerSectorBe;
	}
	if(sector_offset_ < 0)
	{
		status_ = static_cast<u8>(status_ | kStatusSeekError);
		wait_data_rd_ = false;
		data_reg_ = 0;
		return;
	}
	if(tstates_ < sector_positioning_)
	{
		status_ = static_cast<u8>(status_ | kStatusBusy);
		return;
	}
	if(sector_positioning_ >= 0)
	{
		sector_positioning_ = -1;
		timeout_ = tstates_ + kPerSectorBe;
	}
	if(wait_data_rd_)
	{
		if(tstates_ > timeout_) status_ = static_cast<u8>(status_ | kStatusTr00);
		else status_ = static_cast<u8>(status_ | kStatusDrq | kStatusBusy);
		return;
	}
	if(counter_ > 0)
	{
		timeout_ = tstates_ + kPerSectorBe;
		u8 value = 0;
		switch(counter_)
		{
		case 6: value = track_reg_; break;
		case 5: value = static_cast<u8>(side_); break;
		case 4: value = sector_reg_; break;
		case 3: value = 0x01; break;   // 256 bytes: 0x0100
		case 2: value = 0x00; break;
		default: value = 0x00; break;  // the CRC (a TRD carries none to check)
		}
		--counter_;
		ProvideReadData(value);
		status_ = static_cast<u8>(status_ | kStatusDrq | kStatusBusy);
	}
}

void BetaDisc::StepReadTrack(u8 command, bool first)
{
	// K1818VG93.cmdReadTrack: the track's raw data. A TRD has no gaps to model,
	// so the track is its sixteen sectors back to back.
	(void)command;
	ResetStatus(true);
	if(disk_size_ <= 0)
	{
		status_ = static_cast<u8>(status_ | kStatusNotReady);
		return;
	}
	const int track_offset = OffsetOf(track_reg_, side_, 1);
	if(first)
	{
		counter_ = 0;
		sector_offset_ = track_offset;
		sector_count_ = track_offset < 0 ? 0 : kSectorsPerTrack * kSectorSize;
		timeout_ = tstates_ + kPerSectorBe;
	}
	if(track_offset < 0)
	{
		status_ = static_cast<u8>(status_ | kStatusSeekError);
		return;
	}
	if(wait_data_rd_)
	{
		if(tstates_ > timeout_) status_ = static_cast<u8>(status_ | kStatusTr00);
		else status_ = static_cast<u8>(status_ | kStatusDrq | kStatusBusy);
		return;
	}
	if(counter_ >= sector_count_)
	{
		status_ = static_cast<u8>(status_ & ~kStatusBusy);
		return;
	}
	const u8 value = disk_[track_offset + counter_];
	++counter_;
	timeout_ = tstates_ + kPerSectorBe;
	ProvideReadData(value);
	status_ = static_cast<u8>(status_ | kStatusDrq | kStatusBusy);
}

void BetaDisc::StepWriteTrack(u8 command, bool first)
{
	// K1818VG93.cmdWriteTrack (a format). A TRD cannot be formatted, so the
	// command reports not-found like a write-protected disk would.
	(void)command;
	(void)first;
	ResetStatus(true);
	status_ = static_cast<u8>(status_ | kStatusSeekError);
	status_ = static_cast<u8>(status_ & ~kStatusBusy);
}

} // namespace zxpoly
