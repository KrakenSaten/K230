//! The chat partition, as a file: a flash in memory whose every write and
//! erase also reaches the file, so the chat store finds its chats, peers
//! and channel list there when the service starts again.
//!
//! Adapted from UMSHNO's `firmware/host-communicator/src/flash.rs`
//! (MIT OR Apache-2.0). One change: each write and erase is synced
//! (`sync_data`) before it is reported done, because on Doors the file is
//! the device's only copy and a power cut is an ordinary event, not a
//! closed laptop lid. The store above is `sequential-storage`, which is
//! built to survive a write cut part way; a write the kernel still held
//! in its page cache would not even be part way.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::fs::{File, OpenOptions};
use std::io::{self, Read, Seek, SeekFrom, Write};
use std::ops::Range;
use std::path::Path;

use embedded_storage_async::nor_flash::{
    ErrorType, MultiwriteNorFlash, NorFlash, NorFlashError, NorFlashErrorKind, ReadNorFlash,
};
use umsh_communicator::{RamFlash, RamFlashError};

/// The chat partition's size: the Pager's and the host communicator's.
pub const SIZE: usize = 2 * 1024 * 1024;

pub struct FileFlash {
    flash: RamFlash,
    file: File,
}

#[derive(Debug)]
pub enum FileFlashError {
    Flash(RamFlashError),
    File,
}

impl NorFlashError for FileFlashError {
    fn kind(&self) -> NorFlashErrorKind {
        match self {
            Self::Flash(error) => error.kind(),
            Self::File => NorFlashErrorKind::Other,
        }
    }
}

impl FileFlash {
    /// The flash kept in `path`. A missing file is made, erased. A file of
    /// any other size is not this store's and is refused rather than
    /// overwritten: it may be the only copy of somebody's chats.
    pub fn open(path: &Path) -> io::Result<Self> {
        let fresh = !path.exists();
        let mut file = OpenOptions::new()
            .read(true)
            .write(true)
            .create(true)
            .truncate(false)
            .open(path)?;
        let mut bytes = Vec::new();
        file.read_to_end(&mut bytes)?;
        if bytes.is_empty() && fresh {
            bytes = vec![0xFF; SIZE];
            file.seek(SeekFrom::Start(0))?;
            file.write_all(&bytes)?;
            file.sync_all()?;
        } else if bytes.len() != SIZE {
            return Err(io::Error::other(format!(
                "{} is {} bytes, not the {} of a chat partition; left as it is",
                path.display(),
                bytes.len(),
                SIZE
            )));
        }
        Ok(Self {
            flash: RamFlash::from_bytes(bytes),
            file,
        })
    }

    /// The octets in `range` reach the file, and the disk, as the flash
    /// now holds them.
    fn keep(&mut self, range: Range<usize>) -> Result<(), FileFlashError> {
        let kept = self
            .file
            .seek(SeekFrom::Start(range.start as u64))
            .and_then(|_| self.file.write_all(&self.flash.bytes()[range]))
            .and_then(|()| self.file.sync_data());
        kept.map_err(|_| FileFlashError::File)
    }
}

impl ErrorType for FileFlash {
    type Error = FileFlashError;
}

impl ReadNorFlash for FileFlash {
    const READ_SIZE: usize = RamFlash::READ_SIZE;

    async fn read(&mut self, offset: u32, bytes: &mut [u8]) -> Result<(), Self::Error> {
        self.flash
            .read(offset, bytes)
            .await
            .map_err(FileFlashError::Flash)
    }

    fn capacity(&self) -> usize {
        SIZE
    }
}

impl NorFlash for FileFlash {
    const WRITE_SIZE: usize = RamFlash::WRITE_SIZE;
    const ERASE_SIZE: usize = RamFlash::ERASE_SIZE;

    async fn erase(&mut self, from: u32, to: u32) -> Result<(), Self::Error> {
        self.flash
            .erase(from, to)
            .await
            .map_err(FileFlashError::Flash)?;
        self.keep(from as usize..to as usize)
    }

    async fn write(&mut self, offset: u32, bytes: &[u8]) -> Result<(), Self::Error> {
        self.flash
            .write(offset, bytes)
            .await
            .map_err(FileFlashError::Flash)?;
        self.keep(offset as usize..offset as usize + bytes.len())
    }
}

impl MultiwriteNorFlash for FileFlash {}
