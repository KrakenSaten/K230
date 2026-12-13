//! pocketipc (docs/api/pocketipc.md) in Rust: a 4-byte big-endian length,
//! then that many bytes of UTF-8 JSON encoding one object, at most 1 MiB.
//!
//! The server side is the mesh.* socket this service answers on; the client
//! side is its connection to radiod. Both run on the service's one thread.
//!
//! Backpressure follows pocketipc's own policy: a client that stops reading
//! is given 200 ms per frame to drain and is then disconnected, so one slow
//! reader cannot stall the service. Here each client's frames wait in a
//! bounded queue its own writer task drains; a client whose queue is full is
//! dropped at once, which bounds the memory a stalled client can hold.
//!
//! Copyright (c) 2026 PocketOS authors.
//! SPDX-License-Identifier: Apache-2.0

use std::cell::{Cell, RefCell};
use std::rc::Rc;
use std::time::Duration;

use serde_json::{Value, json};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::sync::mpsc;

/// pocketipc's largest frame.
pub const MAX_FRAME: usize = 1 << 20;
/// pocketipc's `POCKETIPC_SEND_TIMEOUT_MS`.
pub const SEND_TIMEOUT: Duration = Duration::from_millis(200);
/// Frames one client may have waiting before it is dropped as stalled.
pub const CLIENT_QUEUE: usize = 256;

/// pocketipc's error codes.
pub mod code {
    pub const UNKNOWN_METHOD: i64 = 1;
    pub const INVALID_PARAMS: i64 = 2;
    pub const POLICY: i64 = 3;
    pub const BACKEND: i64 = 4;
    pub const BUSY: i64 = 5;
    pub const UNSUPPORTED: i64 = 6;
}

/// An error answer: a pocketipc code and the reason in words.
#[derive(Debug, Clone, PartialEq)]
pub struct Refusal {
    pub code: i64,
    pub message: String,
}

impl Refusal {
    pub fn new(code: i64, message: impl Into<String>) -> Self {
        Self {
            code,
            message: message.into(),
        }
    }
}

/// Encodes one object as a frame.
pub fn encode(value: &Value) -> Vec<u8> {
    let body = serde_json::to_vec(value).unwrap_or_else(|_| b"{}".to_vec());
    let mut frame = Vec::with_capacity(4 + body.len());
    frame.extend_from_slice(&(body.len() as u32).to_be_bytes());
    frame.extend_from_slice(&body);
    frame
}

/// Why a frame could not be read.
#[derive(Debug)]
pub enum ReadError {
    /// The peer closed the connection, or it failed.
    Closed,
    /// Longer than [`MAX_FRAME`], or not a JSON object: the peer is
    /// disconnected, as pocketipc does.
    Malformed,
}

/// Reads one frame: one JSON object.
pub async fn read_frame<R: AsyncReadExt + Unpin>(reader: &mut R) -> Result<Value, ReadError> {
    let mut header = [0u8; 4];
    reader
        .read_exact(&mut header)
        .await
        .map_err(|_| ReadError::Closed)?;
    let len = u32::from_be_bytes(header) as usize;
    if len > MAX_FRAME {
        return Err(ReadError::Malformed);
    }
    let mut body = vec![0u8; len];
    reader
        .read_exact(&mut body)
        .await
        .map_err(|_| ReadError::Closed)?;
    match serde_json::from_slice::<Value>(&body) {
        Ok(value) if value.is_object() => Ok(value),
        _ => Err(ReadError::Malformed),
    }
}

/// One connected mesh.* client, as the event hub sees it.
pub struct Client {
    pub id: u64,
    pub subscribed: Cell<bool>,
    tx: mpsc::Sender<Vec<u8>>,
    /// Set when the client is to be dropped; its tasks see it and end.
    pub dropped: Cell<bool>,
}

impl Client {
    /// Queues `frame` for the client; false, and the client marked for
    /// dropping, when it is not keeping up.
    pub fn send(&self, frame: Vec<u8>) -> bool {
        if self.dropped.get() {
            return false;
        }
        match self.tx.try_send(frame) {
            Ok(()) => true,
            Err(_) => {
                self.dropped.set(true);
                false
            }
        }
    }
}

/// The clients of the mesh.* socket, and the one place events go out.
#[derive(Default)]
pub struct Hub {
    clients: RefCell<Vec<Rc<Client>>>,
    next_id: Cell<u64>,
    /// Frames not delivered because a client fell behind, since start.
    pub dropped_clients: Cell<u64>,
}

impl Hub {
    pub fn add(&self, tx: mpsc::Sender<Vec<u8>>) -> Rc<Client> {
        let id = self.next_id.get() + 1;
        self.next_id.set(id);
        let client = Rc::new(Client {
            id,
            subscribed: Cell::new(false),
            tx,
            dropped: Cell::new(false),
        });
        self.clients.borrow_mut().push(client.clone());
        client
    }

    pub fn remove(&self, id: u64) {
        self.clients.borrow_mut().retain(|client| client.id != id);
    }

    pub fn count(&self) -> usize {
        self.clients.borrow().len()
    }

    pub fn subscribers(&self) -> usize {
        self.clients
            .borrow()
            .iter()
            .filter(|client| client.subscribed.get())
            .count()
    }

    /// Sends `event` with `data` to every subscribed client.
    pub fn broadcast(&self, event: &str, data: Value) {
        let clients = self.clients.borrow();
        if !clients.iter().any(|client| client.subscribed.get()) {
            return;
        }
        let frame = encode(&json!({ "event": event, "data": data }));
        for client in clients.iter().filter(|client| client.subscribed.get()) {
            if !client.send(frame.clone()) {
                self.dropped_clients.set(self.dropped_clients.get() + 1);
            }
        }
    }
}

/// Writes queued frames to a client's socket, each within
/// [`SEND_TIMEOUT`]; returns when the client is dropped or its socket fails.
pub async fn writer<W: AsyncWriteExt + Unpin>(
    mut socket: W,
    mut rx: mpsc::Receiver<Vec<u8>>,
    client: Rc<Client>,
) {
    while let Some(frame) = rx.recv().await {
        if client.dropped.get() {
            break;
        }
        match tokio::time::timeout(SEND_TIMEOUT, socket.write_all(&frame)).await {
            Ok(Ok(())) => {}
            _ => {
                client.dropped.set(true);
                break;
            }
        }
    }
}

/// A response frame for request `id`.
pub fn response(id: &Value, answer: Result<Value, Refusal>) -> Vec<u8> {
    match answer {
        Ok(result) => encode(&json!({ "id": id, "result": result })),
        Err(refusal) => encode(&json!({
            "id": id,
            "error": { "code": refusal.code, "message": refusal.message }
        })),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[tokio::test(flavor = "current_thread")]
    async fn a_frame_reads_back_as_written() {
        let value = json!({ "id": 7, "method": "mesh.status", "params": {} });
        let frame = encode(&value);
        assert_eq!(&frame[..4], &((frame.len() - 4) as u32).to_be_bytes());
        let mut reader = &frame[..];
        assert_eq!(read_frame(&mut reader).await.unwrap(), value);
    }

    #[tokio::test(flavor = "current_thread")]
    async fn an_oversized_frame_is_refused_before_it_is_read() {
        let mut frame = ((MAX_FRAME + 1) as u32).to_be_bytes().to_vec();
        frame.extend_from_slice(b"{}");
        let mut reader = &frame[..];
        assert!(matches!(
            read_frame(&mut reader).await,
            Err(ReadError::Malformed)
        ));
    }

    #[tokio::test(flavor = "current_thread")]
    async fn a_frame_that_is_not_an_object_is_refused() {
        let frame = encode(&json!([1, 2, 3]));
        let mut reader = &frame[..];
        assert!(matches!(
            read_frame(&mut reader).await,
            Err(ReadError::Malformed)
        ));
    }

    #[tokio::test(flavor = "current_thread")]
    async fn a_client_that_falls_behind_is_dropped_not_waited_for() {
        let hub = Hub::default();
        let (tx, _rx) = mpsc::channel(2);
        let client = hub.add(tx);
        client.subscribed.set(true);
        for _ in 0..3 {
            hub.broadcast("mesh.state", json!({}));
        }
        assert!(client.dropped.get());
        assert_eq!(hub.dropped_clients.get(), 1);
    }
}
