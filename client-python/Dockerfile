FROM python:3.11-slim

WORKDIR /app

COPY client.py .
COPY template.html .

EXPOSE 8080

CMD ["python", "-u", "client.py"]
