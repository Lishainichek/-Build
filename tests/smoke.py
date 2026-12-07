import io
import json
import sys
import uuid
import zipfile
from urllib.error import HTTPError
from urllib.request import Request, urlopen


def call(base, path, body=None, headers=None):
    request = Request(base + path, data=body, headers=headers or {})
    try:
        response = urlopen(request, timeout=20)
    except HTTPError as error:
        response = error
    with response:
        return response.status, json.load(response)


def submit(base, assignment, filename=None, content=b"", student="Иван Петров"):
    boundary = uuid.uuid4().hex
    parts = []
    for key, value in (("student", student), ("assignment_id", assignment)):
        parts.append(
            f'--{boundary}\r\nContent-Disposition: form-data; name="{key}"\r\n\r\n'
            f'{value}\r\n'.encode()
        )
    if filename is not None:
        parts.append(
            f'--{boundary}\r\nContent-Disposition: form-data; name="file"; filename="{filename}"\r\n'
            'Content-Type: application/octet-stream\r\n\r\n'.encode()
            + content + b"\r\n"
        )
    parts.append(f"--{boundary}--\r\n".encode())
    return call(base, "/submissions", b"".join(parts), {
        "Content-Type": f"multipart/form-data; boundary={boundary}"
    })


def zip_bytes(**files):
    stream = io.BytesIO()
    with zipfile.ZipFile(stream, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, contents in files.items():
            archive.writestr(name, contents)
    return stream.getvalue()


def smoke(base):
    assignment = "test-" + uuid.uuid4().hex[:8]
    path = f"/assignments/{assignment}/reports"
    assert call(base, path) == (200, {
        "assignment_id": assignment, "total": 0, "passed": 0, "failed": 0, "reports": []
    })
    missing_status, missing = call(base, "/reports/" + "f" * 32)
    assert (missing_status, missing["error"]) == (404, "report_not_found")

    main = b"int main(int argc, char** argv) { return 0; }"
    cases = [
        ("main.cpp", main, True),
        ("решение.CC", b"/* header */ int main () { }", True),
        ("work.zip", zip_bytes(**{"project/решение.cpp": main}), True),
        ("empty.cpp", b"", False),
        ("notes.txt", main, False),
        ("only_comment.cpp", b'// int main() {}\nconst char* s = "int main() {}";', False),
        ("declaration.cpp", b"int main();", False),
        ("readme.zip", zip_bytes(**{"README.md": "Текст"}), False),
        ("broken.zip", zip_bytes(**{"main.cpp": main})[:-18], False),
        ("large.zip", zip_bytes(**{"main.cpp": main, "large.txt": b"a" * (24 * 1024 * 1024)}), False),
    ]
    submissions = set()
    for name, contents, expected in cases:
        status, report = submit(base, assignment, name, contents)
        assert status == 201, (name, status, report)
        assert report["success"] is expected, (name, report)
        assert report["status"] == ("passed" if expected else "failed"), report
        assert report["size_bytes"] == len(contents) and report["filename"] == name, report
        assert report["student"] == "Иван Петров" and report["assignment_id"] == assignment, report
        assert report["details"], report
        submission_id = report["submission_id"]
        assert report["artifact_id"] == submission_id and submission_id not in submissions, report
        submissions.add(submission_id)
        assert call(base, "/reports/" + submission_id) == (200, report)
        print(f"OK {name}: {report['status']}")

    status, invalid = submit(base, assignment)
    assert (status, invalid["error"]) == (400, "invalid_submission")
    status, invalid = submit(base, "../bad", "main.cpp", main)
    assert (status, invalid["error"]) == (400, "invalid_submission")
    status, invalid = submit(base, assignment, "main.cpp", main, student="  ")
    assert (status, invalid["error"]) == (400, "invalid_submission")
    status, invalid = submit(base, assignment, "big.cpp", b"x" * (10 * 1024 * 1024 + 1))
    assert (status, invalid["error"]) == (413, "file_too_large")

    status, summary = call(base, path)
    assert (status, summary["total"], summary["passed"], summary["failed"]) == (200, 10, 3, 7)
    assert {report["submission_id"] for report in summary["reports"]} == submissions
    other = "other-" + uuid.uuid4().hex[:8]
    assert call(base, f"/assignments/{other}/reports")[1]["total"] == 0
    print("OK валидация, отдельные отчёты и сводка")


if __name__ == "__main__":
    smoke(sys.argv[1].rstrip("/") if len(sys.argv) > 1 else "http://127.0.0.1:8080")
