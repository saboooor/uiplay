//! Small, ownership-explicit C ABI for C++ and C#. See include/uiplay.h.

use crate::{FRAME_BYTES, MAX_READ_FRAMES, Receiver, ReceiverError, Transport};
use std::{
    ffi::{CStr, CString, c_char},
    panic::{AssertUnwindSafe, catch_unwind},
    ptr,
};

fn string(value: &str) -> *mut c_char {
    CString::new(value)
        .unwrap_or_else(|_| c"Invalid string".to_owned())
        .into_raw()
}

fn command(
    receiver: Option<&Receiver>,
    f: impl FnOnce(&Receiver) -> Result<(), ReceiverError>,
) -> *mut c_char {
    let Some(receiver) = receiver else {
        return string("Invalid receiver.");
    };
    match catch_unwind(AssertUnwindSafe(|| f(receiver))) {
        Ok(Ok(())) => ptr::null_mut(),
        Ok(Err(error)) => string(&error.to_string()),
        Err(_) => string("The receiver encountered an internal error."),
    }
}

#[unsafe(no_mangle)]
extern "C" fn uiplay_receiver_new() -> *mut Receiver {
    Box::into_raw(Box::default())
}

#[unsafe(no_mangle)]
unsafe extern "C" fn uiplay_receiver_free(receiver: *mut Receiver) {
    if !receiver.is_null() {
        // SAFETY: The caller relinquishes our allocation after all calls finish.
        let _ = catch_unwind(AssertUnwindSafe(|| {
            drop(unsafe { Box::from_raw(receiver) })
        }));
    }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn uiplay_string_free(value: *mut c_char) {
    if !value.is_null() {
        // SAFETY: Strings returned by this API are allocated with CString::into_raw.
        drop(unsafe { CString::from_raw(value) });
    }
}

#[unsafe(no_mangle)]
unsafe extern "C" fn uiplay_start(
    receiver: Option<&Receiver>,
    name: *const c_char,
    device_id: *const c_char,
) -> *mut c_char {
    if name.is_null() {
        return string(&ReceiverError::InvalidName.to_string());
    }
    // SAFETY: name is a NUL-terminated string valid for this call.
    command(receiver, |r| {
        let name = unsafe { CStr::from_ptr(name) }
            .to_str()
            .map_err(|_| ReceiverError::InvalidName)?;
        let id = if device_id.is_null() {
            ""
        } else {
            // SAFETY: The optional ID has the same C string lifetime as name.
            unsafe { CStr::from_ptr(device_id) }
                .to_str()
                .unwrap_or_default()
        };
        r.start(name.into(), id.into()).map(|_| ())
    })
}

#[unsafe(no_mangle)]
extern "C" fn uiplay_stop(receiver: Option<&Receiver>) -> *mut c_char {
    command(receiver, |r| {
        r.stop();
        Ok(())
    })
}

#[unsafe(no_mangle)]
extern "C" fn uiplay_control(receiver: Option<&Receiver>, action: u32) -> *mut c_char {
    let action = match action {
        0 => Transport::Previous,
        1 => Transport::Toggle,
        2 => Transport::Next,
        _ => return string("Unknown transport command."),
    };
    command(receiver, |r| r.control(action))
}

#[unsafe(no_mangle)]
extern "C" fn uiplay_snapshot(receiver: Option<&Receiver>) -> *mut c_char {
    let Some(receiver) = receiver else {
        return ptr::null_mut();
    };
    catch_unwind(AssertUnwindSafe(|| {
        serde_json::to_string(&receiver.snapshot()).map_or(ptr::null_mut(), |json| string(&json))
    }))
    .unwrap_or(ptr::null_mut())
}

#[unsafe(no_mangle)]
unsafe extern "C" fn uiplay_read_pcm(
    receiver: Option<&Receiver>,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let Some(receiver) = receiver else { return 0 };
    if out.is_null() || capacity < FRAME_BYTES {
        return 0;
    }
    let count = capacity.min(MAX_READ_FRAMES * FRAME_BYTES);
    // SAFETY: out is an exclusive initialized buffer of at least capacity bytes.
    let bytes = unsafe { std::slice::from_raw_parts_mut(out, count) };
    catch_unwind(AssertUnwindSafe(|| receiver.read_into(bytes))).unwrap_or(0)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn uiplay_artwork(
    receiver: Option<&Receiver>,
    revision: u64,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let Some(receiver) = receiver else { return 0 };
    catch_unwind(AssertUnwindSafe(|| {
        let art = receiver.artwork(revision);
        if !out.is_null() && !art.is_empty() && art.len() <= capacity {
            // SAFETY: out is writable for capacity bytes and disjoint from our allocation.
            unsafe { ptr::copy_nonoverlapping(art.as_ptr(), out, art.len()) };
        }
        art.len()
    }))
    .unwrap_or(0)
}
